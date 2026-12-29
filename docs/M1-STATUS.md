# M1 status: headless core

M1 is the program without a window. What it must achieve is in [PLAN.md](../PLAN.md), section 11.

**Status on 2026-12-29: finished.** All planned features are written, and the complete tests pass on Windows and Linux with the same
code. Both systems save the example parts with the same content, down to the last byte of the geometry; only the random `id` differs.

The project is on [GitHub](https://github.com/Bitecoin14/vulcano) since 2026-12-29. In the first run there, everything passed on Linux, and
29 of 30 tests on Windows. The last one had found a real fault: a program that mostly waited for the disk counted as stuck, so an
import from a slow drive could have been stopped by mistake. It is corrected together with M2.

## Try it

```
vulcano run examples/bracket.json --step bracket.step --save bracket.vpart
vulcano run examples/flange.json --stl flange.stl      # made from sketches
vulcano check bracket.vpart
vulcano convert bracket.step bracket.stl --tolerance "0.02 mm"
vulcano measure bracket.vpart hole1.1/side hole1.2/side
vulcano profile bracket.vpart report.html            # heatmap, and a trace for ui.perfetto.dev
vulcano commands                                       # every command as JSON Schema
vulcano recover <journal>                              # work from before a crash
```

A script is a list of commands. Every length can be an expression with units:

```json
[
  { "cmd": "set_parameter", "name": "width", "value": "100 mm" },
  { "cmd": "box", "name": "plate", "size": ["width", "width / 2", 10] },
  { "cmd": "sketch", "name": "slot", "plane": "plate/top",
    "shapes": [{ "shape": "rectangle", "centre": ["width / 2", 25], "size": [30, 8] }] },
  { "cmd": "extrude", "sketch": "slot", "operation": "cut", "through": true },
  { "cmd": "fillet", "radius": 3, "edges": [{ "between": ["plate/top", "plate/left"] }] }
]
```

## What works

| ID | Feature | State |
|---|---|---|
| SK-01 to SK-06 | Sketches | Lines, circles, arcs, points, rectangles; 17 constraints; on a plane or a flat face. Contradicting constraints are named |
| SM-01, SM-02 | Extrude, revolve | By distance, both sides, symmetric, through all; full or partial turn |
| SM-03 | Booleans, several bodies | `"operation": "new"` starts another body; `combine` joins, cuts or intersects bodies |
| SM-04, SM-05 | Fillet, chamfer | One radius for all edges; chamfers with one distance, two, or an angle. A size that is too large is refused with the largest that works |
| SM-06 | Primitives | Box, cylinder, cone, torus, sphere |
| - | Holes | Simple holes, blind or through. Standard sizes and threads come in M3 |
| DC-01 to DC-03 | Feature tree, edits, parameters | Only features that depend on a change are calculated again. Changing one body leaves the others alone |
| DC-04 | Undo and redo | The oldest steps are forgotten above about 1 GB |
| DC-05 | Journal and recovery | Done in the core. `vulcano run` does not write a journal, because the script itself is the record |
| DC-06 | Stable references | Faces and edges have names that survive edits |
| DC-12 | Part data | Done |
| IN-01 | Measure | Faces, edges, distances and angles |
| IN-02, IN-03, ST-02 | Mass, validity, model checks | Done |
| IO-01 | Native file | Zip with readable `model.json` and the finished shapes, see [FILE-FORMAT.md](FILE-FORMAT.md). Contains a small picture since M2 |
| IO-02 | STEP | Export is always read back and compared. Import runs in a separate process, because damaged files can crash the kernel |
| IO-03 | STL | Export checks the triangles and every body in the finished file. Import gives a mesh that can be measured, not cut |
| ST-01 | Standards profile | Every document stores its editions. They come from `standards/iso/pack.json` and **nobody has checked them against the documents yet** |
| AI-01, AI-02 | Schemas, command line | Done |
| PF-01, PF-02 | Recorder, report | Done |
| PF-03 | Heatmaps in CI | Works on GitHub since 2026-12-29 |

Assemblies and drawings have a file format and `vulcano check` finds broken links. The commands to edit them come in M5 and M6.

## Rules the code follows

1. **Every change is a command.** A refused command changes nothing, not even the undo list.
2. **One table defines the commands** (`src/document/definitions.cpp`). Checks, help texts and the schema all come from it.
3. **OCCT is only used inside `src/geometry` and `src/io`,** and Qt nowhere in `src`. The test `cad_architecture` checks this.
4. **Kernel results are never trusted.** Booleans, fillets, meshes and exports are checked by separate code, and a wrong result is refused.
5. **Files are replaced in one step.** The previous version stays as `.bak`.
6. **A feature changes exactly one body,** and says which if there are several. The program asks instead of guessing.

## Tests

`cad_tests` compares results with textbook formulas; runs, undoes, redoes and fails every command; solves random sketches; opens
hundreds of damaged files; and recovers work from interrupted journals. A new command without an example in
`tests/commands_test.cpp` makes the tests fail.

## Speed

`scripts/bench.py` runs 21 benchmarks, compares two builds, and draws heatmaps across commits.

| | Linux, before | Linux, now | Windows, now | Budget |
|---|---|---|---|---|
| Edit a feature in the middle of 50 | 502 ms | 197 ms | 196 ms | 300 ms |
| Build a part with 200 features | 11.7 s | 4.7 s | 4.3 s | none set |

Linux ran in WSL 2 on the same computer.

Drilling asked the kernel for the exact size of the part, which took longer than the cut itself. A rough size is enough there. Of what
is left, almost half is the check of each fillet's volume.

## Known problems

- **Newly built programs once stopped starting on Windows,** and the `CMakeLists.txt` files became write-protected. Both were fine
  again after a restart. Avast's behaviour check used a full processor core at the time; that it was the cause is likely, not proven.
  It began after a test that started about 700 fresh copies of the programs, so don't do that. The very first start after a build can
  still take 15 s. For users: the import gives up on a reader that does nothing for 20 s, tries once more, and then says so.
- **The finished shapes in a part file are read by the main program.** A file that someone manipulated on purpose could crash it. STEP
  files are safe from this, because `vulcano-worker` reads them.
- **`vulcano` and `vulcano-worker` each contain the geometry kernel,** about 80 MB together on Linux. Sharing it would save almost half.
  On Windows they already share it, and need 48 MB with all libraries.

## Next steps

M2 is described in [M2-STATUS.md](M2-STATUS.md).
