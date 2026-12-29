# src/sketch: flat drawings

A sketch consists of lines, circles, arcs and points, and of constraints such as "parallel" or "20 mm apart". This folder moves the shapes until
all constraints hold, and finds the closed outlines that can become a solid. It knows nothing about solids or files.

| File | What is in it |
|---|---|
| [sketch.hpp](sketch.hpp), [sketch.cpp](sketch.cpp) | `solve()`: from a `Drawing` to a `Solution`. `Drag`: a point follows the mouse as far as the constraints allow; not used by the window yet. Also finds ends that lie in the same place (`missing_joins()`) and makes rectangles |
| [split_solver.hpp](split_solver.hpp), [split_solver.cpp](split_solver.cpp) | `SplitSolver`: divides a sketch into small groups and solves them one after the other |
| [curves.hpp](curves.hpp), [curves.cpp](curves.cpp) | Exact formulas for lines and arcs: where two of them meet, and whether a point lies inside an outline. Used by the two below |
| [profile.hpp](profile.hpp), [profile.cpp](profile.cpp) | `find_profile()`: which shapes form closed outlines, and which outlines are holes in others. Area and size |
| [areas.hpp](areas.hpp), [areas.cpp](areas.cpp) | `find_areas()`: the areas between lines that cross each other. Not used by a command yet, see [M3.1](../../docs/plan/M3.1.md) |

## What happens in `solve()`

1. Ends that are joined become one point, so there is less to solve.
2. The shapes start where the last solve left them, not where they were first drawn. So a sketch changes smoothly.
3. The shapes are brought into line with the sizes they have. Then the sizes change to the wanted ones, in steps if needed. Otherwise a
   sketch could jump to a mirrored form that fits as well.
4. `SplitSolver` does the calculation. Small groups are solved here, larger ones by PlaneGCS from FreeCAD.
5. `sound()` checks every constraint with formulas that don't come from the solver.
6. If there is no solution, `explain()` looks for the constraints that contradict each other, or for the largest value that still works.
7. The result is rounded to ten decimals, so that Windows and Linux store the same numbers.

## Why the splitting

The time PlaneGCS needs grows with the cube of the number of linked constraints. A sketch with 100 constraints can usually be cut into many small
problems. The measurements are in [docs/M0-RESULTS.md](../../docs/M0-RESULTS.md).

Tests: `tests/sketch_test.cpp` compares with answers worked out by hand, and solves 400 random sketches whose exact shape is known. `prototypes/sketch_areas` and
`prototypes/sketch_drag` test areas and dragging with random sketches.
