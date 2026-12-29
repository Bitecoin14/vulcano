# src/io: files for other programs

| File | What is in it |
|---|---|
| [step.hpp](step.hpp), [step.cpp](step.cpp) | STEP, the exchange format of CAD programs: `export_step()` and `read_step()` |
| [stl.hpp](stl.hpp), [stl.cpp](stl.cpp) | STL, triangles for 3D printing: `export_stl()` and `read_stl()` |

Our own files (`.vpart`) are not here but in [src/document](../document/README.md).

## Good to know

- **Every export is read back.** The file gets its final name only if the geometry in it is the same as in the model.
- **STEP files are read in another program.** A damaged one can crash the kernel, so only `apps/worker` calls `read_step()`.
  `src/document/importing.cpp` starts it.
- OCCT keeps its settings for STEP in global variables. So only one export runs at a time.
- STL files don't say what their unit is. The command `import` has the value `unit` for that.

Tests: `tests/exchange_test.cpp`, also with 60 STEP files that were damaged on purpose.
