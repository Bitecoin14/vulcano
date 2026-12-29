# Working on this project

Notes for people and AI agents who change the code. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how the program works and what
happens where.

## Build and test

```
scripts/build.sh linux          # Linux: builds, then runs all tests (about 2 minutes)
scripts\build.ps1               # Windows: the same (about 5 minutes the first time, once the libraries are built)
```

Faster while working: `cmake --build ~/build/linux --target vulcano cad_tests`, then `ctest --test-dir ~/build/linux -R "^cad_|^cli_"` (a second).

The window has its own presets, `windows-gui` and `linux-gui`, and its own tests: `ctest -R "^gui_"`, which need a screen or `xvfb-run`.
`VULCANO_PICTURES=<folder>` keeps pictures of what they saw. Look at them after changing something visible.

## Where things are

Every folder has a README that explains each file in it.

| Folder | Contents |
|---|---|
| `src/base` | Errors, expressions with units, files, starting other programs |
| `src/perf` | Recorder and heatmap report |
| `src/sketch` | Solving sketches and finding their outlines. No OCCT |
| `src/geometry` | The only place for modelling with OCCT: shapes with named faces, booleans, fillets, meshes, measuring, checks |
| `src/document` | Command definitions, parts, parameters, features, bodies, file formats ([FILE-FORMAT.md](docs/FILE-FORMAT.md)) |
| `src/render` | Pictures without a window or graphics card, and PNG files, without OCCT. `view.cpp` is the 3D view of the window, with OCCT and OpenGL |
| `src/commands` | Running commands, undo, journal, describing a model |
| `src/mcp` | The server for AI programs: protocol, tools, permissions |
| `src/io` | STEP and STL |
| `apps/cli` | The `vulcano` program |
| `apps/gui` | The window, with Qt. It sends the same commands as scripts and AI, and has no modelling code of its own |
| `apps/worker` | `vulcano-worker`, which reads STEP files so that a damaged one can't crash `vulcano` |
| `apps/bench` | Benchmarks, run by `scripts/bench.py` |
| `standards` | The standards packs: editions, and later values and rules |
| `tests` | Tests for `src`, and in `tests/ai` the tasks for AI models |
| `prototypes` | Experiments with their measurements (M0, M3.1). Kept as tests of the risky parts |
| `third_party` | FreeCAD's two solvers. **Never change these files** |

## Rules

- **Packages:** only from Microsoft's vcpkg registry (pinned in `vcpkg.json`) or Ubuntu's archive, and only if they work on Windows and
  Linux. Ask before adding one.
- **Free of charge:** nothing may cost money, for the project or for users: no paid services, libraries or accounts, and in CI only GitHub's
  standard machines (never "larger runners"). See [PLAN.md](PLAN.md), section 13.
- **Standards:** never write values or rules from a standard into the code or from memory. They come from a standards pack with a source.
- **Correctness first:** check results with a method that doesn't depend on the one that made them. Compare tests with formulas or
  hand-written answers, not with the program's own output.
- **Kernel and solvers can be wrong without saying so.** Read the lessons in [docs/M0-RESULTS.md](docs/M0-RESULTS.md) before using them.
- **Messages to the user** say what is wrong and what helps, with names and numbers.
- **Same input, same result:** nothing may depend on memory addresses, hash order or thread timing.
- **New command:** add it to `src/document/definitions.cpp`, handle it in `document.cpp` or `session.cpp`, and add a working and a
  failing example to `tests/commands_test.cpp`. `example()` in `definitions.cpp` needs one that AI programs can copy.
- **New tool for AI:** `src/mcp/tools.cpp`. A file name from outside must go through `Access::check`, also inside commands.
- **Measure before optimising:** `vulcano profile script.json report.html`, and `scripts/bench.py` to compare two builds. On Windows, ignore the
  first run after a build; it is much slower. Windows also moves programs without a window to slow cores, and only `bench.py` prevents that.
  If new programs don't start at all, look at the virus scanner first.
- **Explain what you add:** a new file begins with a comment that says what it is for, and gets a line in the README of its folder. If you
  change how something works, change its README and docs/ARCHITECTURE.md too. The test `cad_architecture` finds missing explanations,
  dead links and names that no longer exist, but not sentences that have become wrong.
- **Test on both systems** before calling something finished.

Status: [docs/M1-STATUS.md](docs/M1-STATUS.md), [docs/M2-STATUS.md](docs/M2-STATUS.md), [docs/M3-STATUS.md](docs/M3-STATUS.md),
[docs/M3.1-STATUS.md](docs/M3.1-STATUS.md). Plan: [PLAN.md](PLAN.md).
