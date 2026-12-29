# src/geometry: solid shapes

The only place that models with OCCT, the geometry kernel. Everybody else uses `geometry::Shape` and the functions in the headers without OCCT.

| File | What is in it |
|---|---|
| [geometry.hpp](geometry.hpp) | **Start here.** `Shape`, and all functions that make or change one |
| [geometry.cpp](geometry.cpp) | Boxes, cylinders and other basic shapes; cut, join, intersect; fillet, chamfer; `measure()` and `check()` |
| [sweep.cpp](sweep.cpp) | `extrude()` and `revolve()`, and the plane of a face (`face_frame()`) |
| [storage.cpp](storage.cpp) | `store()` and `restore()`: a shape as bytes for the part file |
| [inspect.hpp](inspect.hpp), [inspect.cpp](inspect.cpp) | Measures faces and edges, and lists all of them with their properties |
| [mesh.hpp](mesh.hpp), [mesh.cpp](mesh.cpp) | Triangles for pictures and 3D printing, checked against the real surface |
| [naming.hpp](naming.hpp), [naming.cpp](naming.cpp) | Names of faces, and finding an edge again after a change |
| [check_boolean.hpp](check_boolean.hpp), [check_boolean.cpp](check_boolean.cpp) | Checks cuts and joins without trusting the kernel |
| [edge_ref.hpp](edge_ref.hpp) | `EdgeRef`: what a document stores about a picked edge. Also `Vec3` |
| [guarded.hpp](guarded.hpp) | Turns errors of the kernel into messages for the user |
| [occt_types.hpp](occt_types.hpp) | Short names for lists and maps of OCCT |

`naming.hpp`, `check_boolean.hpp`, `guarded.hpp` and `occt_types.hpp` include OCCT, so only `geometry`, `io` and `render` can use them.

## How faces are named

| Name | Meaning |
|---|---|
| `plate/top` | The top of the box `plate`. Boxes have left, right (x), front, back (y), bottom and top (z) |
| `hole1/side` | The wall of a hole. `hole1.2/side` is the second one made by the same step |
| `extrude1/side(sketch1/line1)` | The face that `line1` left behind when the sketch was extruded |
| `extrude1/start`, `extrude1/end` | The two flat ends |
| `fillet1/round(plate/left\|plate/top)` | The rounding between two faces |
| `chamfer1/bevel(...)`, `fillet1/corner(...)` | The same for a bevel, and for the piece where several roundings meet |
| `import1/face123` | A face from a STEP file, with its number there |

An edge is named by its two faces: `plate/top & plate/left`.

## Rules

- A `Shape` never changes. Every function returns a new one. So threads can share shapes, and undo is cheap.
- Check a result with something that doesn't depend on the function that made it, such as a formula or the lines in `check_boolean()`.
- Every new face needs a name. `check()` reports faces without one.
- If a feature now gives another result than before, increase `kResultVersion` in `src/document/document.cpp`.
- Before you use a function of OCCT that is new here, read the lessons in [docs/M0-RESULTS.md](../../docs/M0-RESULTS.md).

Tests: `tests/commands_test.cpp`, `tests/solids_test.cpp`, `tests/bodies_test.cpp`.
