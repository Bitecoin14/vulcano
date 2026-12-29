# Vulcano: framework plan

Status: revision 8, 2026-12-29 (analysis added as M8 and M9). **M0** tests pass on Windows and Linux; native Wayland and the first start on Windows are open ([results](docs/M0-RESULTS.md)). **M1** is finished ([status](docs/M1-STATUS.md)). **M2** is written and tested, also with a real AI model ([status](docs/M2-STATUS.md)). **M3** has begun: the window works, without sketching, and people have not tried it yet ([status](docs/M3-STATUS.md)).

| Document | Contents |
|---|---|
| **PLAN.md** (this file) | Goals, architecture, milestones, risks |
| [docs/plan/FEATURES.md](docs/plan/FEATURES.md) | Every planned feature, with ID and milestone |
| [docs/plan/UI.md](docs/plan/UI.md) | User interface: layout, how people work with it, speed and memory, tests with people |
| [docs/plan/STANDARDS.md](docs/plan/STANDARDS.md) | Norms, technical correctness, release rules |
| [docs/plan/PERFORMANCE.md](docs/plan/PERFORMANCE.md) | Heatmaps, profiling tools, budgets, CI checks |
| [docs/plan/M3.1.md](docs/plan/M3.1.md) | Next phase: everything a person needs to model a part |
| [docs/plan/M8.md](docs/plan/M8.md), [docs/plan/M9.md](docs/plan/M9.md) | After version 1.0: meshes and files for analysis, then testing parts by calculation |
| [docs/plan/RESEARCH.md](docs/plan/RESEARCH.md) | Libraries, similar projects, papers, sources |

## 1. Goals

In priority order:

1. **Technical correctness:** models are geometrically valid, and released drawings follow the stated ISO standards.
   When this conflicts with any goal below, correctness wins.
2. **Compatibility:** open and save the formats other CAD programs, slicers and laser cutters use. After version 1.0 also those of programs
   for strength, heat and flow analysis.
3. **Speed:** the UI never freezes, and an edit only recomputes what it affects.
4. **Compactness:** small download, few dependencies, no bundled browser or runtime.
5. **AI-friendly:** an AI can do everything a user can, through a documented interface, with any provider.

**Standing rules:**

- **Free of charge** (decided): nobody needs money to use, build, test or publish Vulcano. No paid versions, features, accounts or services,
  and it works without the internet. Whatever costs money can only be an extra that nothing depends on. Section 13 says how.
- Resource use is always visible. The heatmaps ship in every build, not only developer builds.
- **Analysis only on request** (decided): no analysis mesh and no analysis is made, loaded or prepared until the user starts a test or saves in a
  format that needs one. Until then it costs no time and no memory, and a test proves that ([M8](docs/plan/M8.md), section 1).

Platforms: Windows 10/11 and Linux, both x64. Minimum computer: 4 GB of memory, 1366 x 768 pixels, OpenGL 3.3 (decided). Licence: **LGPL-2.1-or-later** (decided). Drawing standards: **ISO** (decided).

**First users to design for:** makers, small workshops and mechanical designers who need parts, assemblies of
up to about 500 components, and drawings that a manufacturer can use.

**Not in v1:** ASME drawing profile, CAM, photorealistic rendering, cloud sync, freeform surfacing, sheet metal, macOS. Analysis (strength,
heat, flow) follows right after v1 as M8 and M9.

## 2. Architecture

Every change to a model is a **command**: a named operation with typed parameters. The GUI, command line,
AI and future Python scripts all submit the same commands.

```
   GUI (Qt)      CLI       AI (MCP)     Python (later)
      +-----------+-----+-----+--------------+
                        v
        Command layer: validate, run, undo, journal
                        v
        Documents: Part  <---  Assembly
                     ^            ^
                     +-- Drawing -+     (reads both, changes neither)
                        |
          +-------------+--------------+------------------+
          v             v              v                  v
     Geometry       Solvers       Standards packs    Import/export,
     (OCCT)     sketch, assembly  data and checks    meshing, rendering

   Performance recorder: receives timings from every layer above
```

```json
{ "cmd": "extrude", "sketch": "sketch1", "distance": "height * 2", "operation": "join" }
```

### Rules enforced by CI

1. The core never depends on Qt; it is built and tested without it.
2. Only `geometry/`, `io/` and `render/` may include OCCT headers.
3. A model can only be changed through a command.
4. Every command has a schema, an undo test, a failure test and a performance zone.
5. Dependencies are pinned. A new one needs a written reason, a licence check and a size measurement.
6. No standard's values or rules are written into program code; they come from a standards pack.
7. Every drawing rule has a clause reference, a passing test, a failing test and a named reviewer.

### Threads

- One document thread owns the model. The GUI, renderer and AI read **immutable snapshots**.
- A worker pool runs recompute, meshing and export.
- OCCT attaches meshes to shapes, so each shape is meshed by one owner and then treated as read-only.
- OCCT 8 allows STEP reading on several threads with one reader each. IGES reading is not thread-safe,
  so IGES jobs run one at a time.

### Cancelling

M0 showed that booleans, shells and STEP conversion stop almost at once when asked. Meshing stops after its current step. Fillets and
reading a STEP file from disk never stop. For those, the result is discarded when it arrives, or the job runs in the worker process.

## 3. Technology

### Package policy (decided)

- Only install software that Microsoft distributes or approves, from trusted publishers.
- **Tools:** Visual Studio Build Tools and vcpkg, both by Microsoft. On Linux: Ubuntu's own archive.
- **Libraries:** only from Microsoft's vcpkg registry, pinned to one tagged release (2026.10.16) that was tested as a set. No own or
  third-party ports.
- **Every library must support both Windows and Linux.** One list, `vcpkg.json`, serves both.
- **One exception (decided):** the source code of FreeCAD's two solvers, unmodified and pinned to its 26.3 release, in `third_party/`.

| Part | Choice | Notes |
|---|---|---|
| Language | C++20 | |
| Geometry kernel | OCCT 8.0.1 | The version in Microsoft's registry. 8.0.2 has more fillet and STEP fixes; move to it when the registry does |
| Sketch solver | PlaneGCS, from FreeCAD's source | 11 files, about 450 KB, unmodified. Works outside FreeCAD (S5). The standalone `libplanegcs` was last updated in 2021, so don't use it |
| Assembly solver | OndselSolver, from FreeCAD's repository (LGPL-2.1) | C++17; includes fixed, revolute, cylindrical, spherical, planar, screw, gear and rack joints. Accurate, but can fail silently: follow the rules in M0-RESULTS.md |
| Drawing views | OCCT hidden line removal | Exact method for released drawings; faster polygon method for previews |
| PDF output | libharu (Zlib licence) | Works without Qt; check font embedding and PDF/A support |
| Drawing font | osifont (LGPL-3.0 with font exception) | Made for ISO 3098; must be checked against the standard |
| Maths for solver | Eigen 5.0.1, Boost Graph (headers) | PlaneGCS works with Eigen 5 |
| UI | Qt 6.11, Widgets only | No QML or WebEngine. Linked dynamically on Windows and statically on Linux; confirm the LGPL terms before the first release |
| Viewport | OCCT's viewer behind our interface | Replaceable |
| JSON | nlohmann/json 3.12 | |
| 3MF | lib3mf 2.5 (BSD-2) | |
| AI protocol | MCP over stdio, own small implementation | No official C++ SDK found |
| Profiling | Own recorder, plus Tracy 0.14 in profiling builds | See PERFORMANCE.md |
| Tests and benchmarks | Catch2 3.16, Google Benchmark 1.9 | |
| Build | CMake presets, Ninja, vcpkg manifest | |

## 4. Document model

Three document types: **part**, **assembly** and **drawing**. They are designed together from M1, because adding links between files,
tolerances and part data later would mean changing the file format.

- **Dimensions, tolerances, surface finish and material belong to the part**, attached to stable face names. Drawings display them.
- **Assemblies refer to parts**; repeated parts share one copy of the geometry in memory.
- **Links** store a document ID, relative path and revision, so moved or changed files are detected and reported.

- **Feature graph:** each feature lists its inputs. An edit marks only its dependents for recompute.
- **Parameters:** named expressions with units. Stored in mm and radians, with unit mismatches rejected.
- **Failed features stay in the tree** with their error and last good shape. Later features are marked
  as affected; nothing is deleted.
- **File:** a zip with `model.json` (readable, versioned, the source of truth), cached geometry and a
  thumbnail. Deleting the cache loses no work, except that **imported geometry is stored as an essential asset**.
- **Cache key:** inputs + feature version + OCCT version, so an upgrade never reuses stale geometry.

### Stable references (topological naming)

The highest-risk part of the design. "Fillet edge 7" breaks when an earlier edit renumbers the edges.

1. Faces are named by origin, e.g. `extrude1/side(sketch1/line3)`, using OCCT's modification history.
2. Edges are named by the faces that meet there; vertices by their edges.
3. If a name no longer matches, compare geometry (type, position, direction, size).
4. If still ambiguous, **mark the feature broken and ask**. Never guess silently.

Lessons from the research:

- FreeCAD's fix records which elements were modified, generated or deleted. Its own docs describe it as a
  mitigation that is still being extended, so we should not promise perfection either.
- Names grow with each operation. Store them once in a table and refer to them by short hash.
- The file records the **naming algorithm version**, so improving it does not break old files.
- OCCT 8's new `BRepGraph` has stable IDs and history, but starts a new generation when a graph is
  rebuilt, and each recompute rebuilds geometry. Treat it as a tool for steps 1 and 2, not the whole answer.
  M0 compares it with the older history API.

## 5. Compatibility

| Format | Import | Export | Milestone | Notes |
|---|---|---|---|---|
| STEP (AP203/214/242) | yes | yes | M1 | Names (also of faces), colours and structure in M4; tolerances (AP242) in M7. Every export is read back and compared |
| STL | yes | yes | M1 | Imported as a mesh. From M4 with the names of areas and a chosen unit, as flow programs need it |
| 3MF | yes | yes | M4 | |
| DXF, SVG | yes | yes | M4 | Own implementation: both C++ DXF libraries found are GPL, which conflicts with our licence |
| FreeCAD `.FCStd` | shapes | no | M4 | History is not converted |
| IGES, BREP, OBJ, glTF | yes | yes | M4 | Mostly provided by OCCT |
| PDF | no | yes | M5 | Drawings, vector and true scale |
| Abaqus/CalculiX, Gmsh, SU2, OpenFOAM, VTK, Nastran meshes | yes | yes | M8 | Volume meshes for analysis, made only on request. See [M8.md](docs/plan/M8.md) |
| SOLIDWORKS, Fusion | no | no | - | Proprietary; users export STEP from those programs |

STEP has no feature history, so imported parts rely on direct editing (M7). Every import reports what was
repaired, skipped or lost.

## 6. Robustness

| Danger | Protection |
|---|---|
| Crash inside the kernel | Journal every command before running it; offer recovery at next start |
| Bad or hostile file | Import in a separate `vulcano-worker` process with time and memory limits |
| Interrupted save | Write a temporary file, flush, then replace; keep the previous version as backup |
| Invalid geometry | Check validity after each feature; report, don't pass it on silently |
| Old or newer file version | Migration steps, each with a test; files that are too new open read-only |
| Zip or path tricks in files | Limit unpacked size; reject paths outside the archive |
| Command crashes on every recovery | Recovery skips the last command and tells the user |

### Testing

| Kind | What it covers |
|---|---|
| Unit | Each module, no window needed |
| Command | Run, undo, redo and fail for every command |
| Geometry | Volume, area, bounding box, face count and validity, within tolerance |
| Naming | A growing set of "edit the sketch, does the fillet survive?" cases |
| Round trip | Export, re-import and compare, for each format |
| Standards | Each drawing rule, plus reference drawings reviewed by a professional |
| Assembly | Known mechanisms: position, remaining freedom, conflicts, interference |
| Fuzzing | Importers and `model.json`, with memory checks (ASan/UBSan); thread checks (TSan) on Linux |
| Performance | Benchmarks and budgets, see PERFORMANCE.md |
| AI | A fixed set of prompts judged by design checks (from M2). Run by hand with a free local model, never needed for a build or a release |

Tests are independent of each other so they can run in parallel. Slow suites are split across CI jobs.

**Test files:** NIST's STEP models (free to use) and models we make ourselves. The Fusion 360 Gallery is for
non-commercial research only, and ABC dataset models belong to their creators, so neither goes in the repository.

## 7. AI integration

### Built-in MCP server (M2)

`vulcano mcp` is started by any MCP-capable AI client. It works headless on a file, or connects to the running app
through a local pipe/socket so the user sees changes live. No network port is opened.

| Tool | Purpose |
|---|---|
| `describe_model` | Feature tree, parameters, dimensions, errors |
| `find_geometry` | Conditions such as "edges, vertical, of the feature pocket1", returning stable names |
| `list_commands` | Commands, schemas and examples, on demand |
| `apply_commands` | Run a batch as one undo step, with a dry-run option |
| `measure` | Distance, volume, mass, interference |
| `run_checks` | Evaluate the design checks (below) |
| `check_standards` | List standards problems in a model or drawing, with rule, clause and location (M5, when there are rules) |
| `render_view` | PNG from one or several angles |
| `get_performance` | Heatmap data: which features and subsystems cost the most |
| `import_file`, `export_file`, `new_model` | Within allowed folders only. Nothing is overwritten or thrown away without saying so |

### What the research changed

- **Measure as well as look.** One study found visual feedback alone misses dimension errors; adding exact kernel
  measurements raised median overlap with the target from 0.81 to 0.96. So `measure` and `render_view` ship together.
- **Design checks** are a normal feature of the model: "fits in 200 x 200 x 200 mm", "exactly one solid", "hole spacing = 40 mm".
  Another study showed that such executable tests also improve generation. They help people equally.
- **Expect mistakes.** Benchmarks show current models often get the overall shape right but the exact parameters
  wrong, and do worse on assemblies. Hence dry runs, single-step undo and optional approval.
- **Typed commands, not code execution.** The FreeCAD MCP servers I found let the AI run Python inside the app.
  Ours has no shell or arbitrary code access.

- **AI can't release drawings.** It may create and check them, but approval always needs a person.

Errors must be actionable: "Fillet failed: radius 5 mm, adjacent face only 3.2 mm wide", with the names involved.
Text inside imported files is treated as data, never as instructions to the AI.

**Later (M7):** an optional chat panel with any provider. It must work completely with a free local model.
Also a Python API, generated from the same schemas. Keys for providers go in the OS credential store. Nothing is sent anywhere unless enabled.

**AI-friendly repository:** `AGENTS.md`, generated command reference, small modules, one-command build and test.

## 8. Technical correctness and standards

Full details in [STANDARDS.md](docs/plan/STANDARDS.md). In short:

- **ISO profile in version 1.0**; ASME later as a separate, complete profile. Never mixed in one document.
- **Three levels:** built in (can't be drawn wrongly), checked (errors block release), and confirmed by a person.
- **Release states:** draft, checked, released. Drafts are marked as such in every export.
- **Editions are recorded** in each document, because they change: two standards relevant to us were replaced in 2026 alone.
- **Limits:** the program can check documentation, not whether a design is fit for its purpose. We never claim certification.

## 9. Assemblies and drawings

### Assemblies

- Joints describe how parts move, such as "revolute", which needs fewer steps than combining several alignment rules.
- The solver reports remaining freedom and names conflicting joints. It never silently moves a fixed part.
- Joints attach to stable names, so they survive part edits. A lost reference is reported, like a lost fillet edge.
- Interference is calculated on exact geometry; simplified shapes are only used to skip parts that are clearly apart.

### Drawings

- Views are calculated from exact geometry in the background and cached. A fast preview appears first, marked as a preview.
- **Dimension values are measured on the 3D model**, never on the flat view, so an angled face can't give a shortened value.
- When the model changes, dimensions follow. A dimension that loses its reference is flagged and blocks release; it is never
  quietly deleted.
- Automatic drawings are a starting proposal for a person to review.
- FreeCAD's TechDraw code (LGPL) is a useful reference. Its ISO line data is based on a 1996 edition, so we won't reuse that data.

## 10. Repository layout

```
src/
  base/       units, errors, ids, logging
  perf/       recorder, zones, heatmap data, report export
  geometry/   OCCT wrapper
  sketch/     entities, constraints, solver adapter
  document/   parameters, feature graph, naming, checks, links, file format
  annotation/ dimensions, tolerances, datums, surface finish on the model
  assembly/   structure, joints, solver adapter, interference, parts list
  drawing/    sheets, views, dimensions, symbols, revisions
  standards/  pack loader, rule engine, conformity reports
  commands/   command definitions, schemas, undo, journal
  io/         one module per format
  render/     pictures without a window; later the view for the GUI
  mcp/        AI server
apps/         cli/  gui/  worker/
standards/    iso/ (data packs, later asme/)
third_party/  planegcs/  ondselsolver/
tests/        unit, naming, roundtrip, standards, fuzz, models
bench/        benchmarks and reference models
docs/
```

## 11. Milestones

A milestone is finished only when its test passes on Windows and Linux and all budgets hold.

### M0: Prove the risky parts

Throwaway prototypes (S1 to S8), each with a pass mark and a fallback. S9 and S10 depend on other people and do not hold up M0.

| # | Question | Pass | If it fails |
|---|---|---|---|
| S1 | Do stable references work? | Fillet survives adding, removing and splitting sketch lines in 20 cases; ambiguous ones are reported | Try the other OCCT history API, then rely more on geometric matching |
| S2 | OCCT viewport in Qt on Windows, X11 and Wayland? | Orbit and select at 60 fps on integrated graphics | Use XWayland; then consider our own renderer |
| S3 | How large and fast is a minimal build? | Within the size and start budgets | Trim OCCT toolkits; then reconsider Dear ImGui |
| S4 | Is the recorder cheap enough? | Under 1% overhead | Fewer zones, then sampling |
| S5 | Does PlaneGCS work outside FreeCAD? | 100-constraint sketch solves within one 60 fps frame | Pin an older Eigen; optimise |
| S6 | Offscreen rendering without a GPU? | Correct PNG in Linux CI | Software OpenGL; then a simple CPU renderer |
| S7 | Are exact drawing views correct and fast enough? | 10 test parts match reference views; 200-face part under 2 s | Repair or report failing cases; combine with the polygon method, clearly marked |
| S8 | Does OndselSolver work outside FreeCAD? | 10 known mechanisms and a 100-part assembly solve correctly | Write a smaller solver for the basic joints |
| S9 | May we publish standard tables? (needed by M3) | Written answer from ISO or the national body | Ship without the tables; users enter their own |
| S10 | Do we have the standards? (needed by M5) | Core documents obtained. A reviewer is already available | Drawings stay "experimental" |

### M1 to M9

| Milestone | Contents | Done when |
|---|---|---|
| **M1: Headless core** | Commands, undo, journal, file format for all three document types, basic solids, model checks, STEP/STL, CLI, recorder | A JSON script builds a bracket that passes all model checks and exports valid STEP; `vulcano profile` shows its heatmap |
| **M2: AI access** | MCP server, offscreen rendering, design checks | An AI client builds a dimensioned bracket from text, passes its checks and recovers from a failed step |
| **M3: Usable GUI** | Sketcher, tree, selection, parameters, standard holes, heatmap panel | 4 of 5 beginners make, change and export a part without help or the CLI. Steps in [UI.md](docs/plan/UI.md) |
| **M3.1: Everything for a part** (approved) | Drawing sketches in the window, basic part tools, order of features, section view, heatmaps in the window | Three test parts are made by hand from an empty file, on both systems and within all limits. Then M3's test with people. Plan: [M3.1.md](docs/plan/M3.1.md) |
| **M4: Compatibility** | Remaining formats, named areas kept in STEP, STL and OBJ, units on export, import reports, export verification, installers | Test models round-trip within tolerance, with their names and units. **Public alpha** |
| **M5: Part drawings** | ISO standards pack, tolerances, sheets, views, dimensions, checker, release states, PDF | 20 reference part drawings pass professional review with no errors |
| **M6: Assemblies** | Structure, joints, interference, assembly drawings, parts lists, standard parts | A 100-part machine moves correctly; 5 reference assembly drawings pass review. **Beta** |
| **M7: Depth** | Sweep, loft, shell, patterns, direct editing, welds, 3D annotations, chat panel, Python | All v1 features in FEATURES.md done and outside standards review passed. **Version 1.0** |
| **M8: Meshes for analysis** | Analysis model, space for flows, tetrahedra and wall layers, quality, files for CalculiX, Abaqus, OpenFOAM, SU2, Gmsh, Nastran | Meshes pass our own checks and open without warnings in those programs; nothing else in Vulcano got slower. **Version 1.1**. Plan: [M8.md](docs/plan/M8.md) |
| **M9: Tests by calculation** | Strength, vibration, buckling, heat, flow; results with their uncertainty | Results match formulas and published tests; a beginner finds out in 10 minutes whether a bracket holds. **Version 1.2**. Plan: [M9.md](docs/plan/M9.md) |

### Working without the standards documents for now

Access to the standards comes later, so the work is ordered around it:

| Until then we can | We can't |
|---|---|
| Complete M0, M1, M2 and M4, and M3 except for standard sizes | Ship built-in thread, clearance hole or fit tables (SM-08 and ST-03 in M3, TO-01 in M5) |
| Build the rule engine, release states and drawing geometry | Mark any drawing rule as verified |
| Use test rules clearly labelled "unverified" | Mark a drawing "Checked" or "Released", or state conformity |

- **In M3**, holes accept typed sizes. Standard sizes are added when ISO 273 and the thread standards are available.
- **M5 can start but not finish** without the documents. The project buys none: they are read where that is
  free, for example in a library, a university or at the reviewer's. They are needed in this order: thread and hole sizes first, then lines, views,
  dimensions and title block, then tolerances.
- **The reviewer** first sees a few sample drawings during S7, so misunderstandings surface early, then the full reference set in M5 and M6.

Part drawings come before assemblies because assembly drawings need the same sheets, views and rules.
AI access comes before the GUI because it needs only the core and tests the command layer early.

## 12. Main risks

| Risk | Early sign | Response |
|---|---|---|
| Stable naming fails on complex parts | S1 below its pass mark | Fail loudly; grow the regression set |
| Kernel fillets or booleans fail | Failures in the geometry tests | Check inputs, clear errors, report upstream with a minimal case |
| OCCT 8 is a young major version | Regressions against 7.9 | Pinned and wrapped; 7.9 is the fallback, without `BRepGraph` |
| Size budget missed | Size report in CI | Trim toolkits and Qt plugins |
| **A released drawing is wrong** | Reference drawing or user report | Release blocker; announce affected versions; add a test |
| Standards text or tables can't be used | S9 | Rules in our own words; user-supplied tables |
| Standards documents arrive late | S10 still open when M4 ends | Continue with M6 structure and joints; drawings stay "experimental" |
| Reviewer becomes unavailable | Reviews delayed | Find a second reviewer before M5; no conformity statement without a review |
| Standards change during development | Three-monthly check | Versioned packs; upgrade assistant |
| Analysis makes the normal program heavier (M8, M9) | The benchmark `without_analysis` | Own programs, loaded only on request; the build fails |
| Somebody trusts a wrong analysis (M9) | Results differ from formulas or a second solver | No result without its checks; uncertainty is shown |
| Drawing views fail on complex shapes | S7 | Report the failure; never export a view known to be incomplete |
| Too much scope for a small team | Milestone tests slipping | Assemblies and drawings greatly increase v1. Cut from M7 first, never from correctness |
| Few contributors | - | Good docs, small modules, starter issues from M1 |
| Licence contamination | GPL code in a pull request | CI licence check. SolveSpace and Dune 3D are GPL: learn from behaviour, never copy code |

## 13. Release and project basics

- **Packages:** Windows installer and portable zip; Linux AppImage, with Flatpak later.
- **Costs: none.** Checked on 2026-12-29:

  | What | How it stays free |
  |---|---|
  | Repository, builds and tests | GitHub charges nothing for public repositories on its standard machines. Larger machines cost money, so they are never used |
  | Downloads | GitHub releases. No own server or domain |
  | Compiler on Windows | Microsoft's Build Tools need a Visual Studio licence. The free Community edition is one, for individuals and for open-source programs |
  | Signing for Windows | The SignPath Foundation signs open-source programs for free, but chooses which. Otherwise unsigned, with checksums |
  | AI access | The MCP server is part of the program. Users choose their AI program, and free local ones must work |
  | Standards | Free access only. Without it, drawings stay "experimental" and say so |
  | Review | Volunteers |

- **Privacy:** no telemetry. Crash and performance reports stay local unless the user shares them.
- **Contributions:** sign-off (DCO), `CONTRIBUTING.md`, `SECURITY.md`, code of conduct.

## 14. Open items

1. **Name:** decided on 2026-12-29. The project is Vulcano, the command `vulcano`, and files end in `.vpart`, `.vassembly` and `.vdrawing`.
2. **Standards documents:** access agreed, but later, and only where it is free. Thread and hole standards needed by M3, the rest by M5.
3. **Permission to publish tables** (S9): ask by M3.
4. **Native Wayland** (S2): test on a PC with Linux installed. The program uses XWayland until then.
5. **First start on Windows** (S3): took 16 s once, probably an antivirus check. Measure on a clean PC, and check whether signing helps (only if it is free, see section 13).
6. **Old graphics** (U0 in UI.md): decide whether to offer Mesa, a new package, for computers without OpenGL 3.3.
