# src: the program without its windows and command line

Everything that makes, stores, checks and describes a part. Each folder is a library. [How Vulcano works](../docs/ARCHITECTURE.md) shows how
they work together.

From the bottom to the top. A folder only uses those above it in this table:

| Folder | In one sentence |
|---|---|
| [base](base/README.md) | Small helpers without any idea of CAD |
| [perf](perf/README.md) | Measures where the time goes |
| [sketch](sketch/README.md) | Flat drawings with constraints |
| [geometry](geometry/README.md) | Solid shapes. Wraps the geometry kernel OCCT |
| [io](io/README.md) | STEP and STL files |
| [render](render/README.md) | Pictures, and the 3D view of the window |
| [document](document/README.md) | The part with its steps, and our own files |
| [commands](commands/README.md) | Changes to a part, with undo and crash recovery |
| [mcp](mcp/README.md) | The server for AI programs |

[CMakeLists.txt](CMakeLists.txt) says which files belong to which library, and which libraries each one may use.

## How the code is written

- Every file starts with a few lines that say what it is for. Headers explain how to use something, `.cpp` files how it works.
- Lengths are in mm and angles in radians everywhere inside the program. Only texts for people use degrees.
- Functions that only one file needs stand in an unnamed `namespace { }` at its top.
- `(feature DC-06)` in a comment refers to [docs/plan/FEATURES.md](../docs/plan/FEATURES.md).
- Coordinates: x points right, y to the back, z up.
