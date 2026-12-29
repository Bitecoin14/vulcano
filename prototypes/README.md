# prototypes: tests of the risky parts

Before a larger part of the program was written, each of these small programs answered one question: does this work at all, and is it fast enough?
The answers, with all numbers, are in [docs/M0-RESULTS.md](../docs/M0-RESULTS.md) and, from `sketch_areas` on, in
[docs/M3.1-STATUS.md](../docs/M3.1-STATUS.md).

The programs are not used by Vulcano. They are still built and run as tests, because a new version of a library could change the answer.

| Folder | Question | Test |
|---|---|---|
| [s1_naming](s1_naming/main.cpp) | Does a fillet stay on the right edge when an earlier step changes? | `s1_naming` |
| [s2_viewport](s2_viewport/main.cpp) | Does OCCT's 3D view work in a Qt window? With [everything.cpp](s2_viewport/everything.cpp): how large does a program with all libraries become? (S3) | `s3_everything`, only in the builds with the window. The viewer itself is started by hand |
| [s4_recorder](s4_recorder/main.cpp) | Can we measure time always, without making the program slower? | `s4_recorder` |
| [s5_sketch_solver](s5_sketch_solver/main.cpp) | Does FreeCAD's sketch solver work outside FreeCAD? And with [split_test.cpp](s5_sketch_solver/split_test.cpp): is it right and fast to solve a sketch in groups? | `s5_sketch_solver`, `split_sketch` |
| [s6_offscreen](s6_offscreen/main.cpp) | Can we make pictures without a window? | `s6_offscreen` |
| [s7_drawing_views](s7_drawing_views/main.cpp) | Are the lines of technical drawings correct, and fast enough? | `s7_drawing_views` |
| [s8_assembly_solver](s8_assembly_solver/main.cpp) | Does FreeCAD's assembly solver work outside FreeCAD? | `s8_assembly_solver` |
| [hole_speed](hole_speed/main.cpp) | Is it right and faster to cut many holes in one operation? | `hole_same`, `hole_speed` |
| [cancel](cancel/main.cpp) | Which operations of OCCT stop when asked to? | `cancel` |
| [sketch_areas](sketch_areas/main.cpp) | Are the areas between crossing lines right? Compared with counting random points | `sketch_areas`, `sketch_areas_speed` |
| [sketch_drag](sketch_drag/main.cpp) | Can a point of a sketch follow the mouse, and how long does a step take? | `sketch_drag` |
| [shells](shells/main.cpp) | How often does OCCT make a wrong hollow body, and do we notice? 200 random parts | `shells`, `shells_speed` |
| [window_layer](window_layer/main.cpp) | Who should draw a sketch over the model, Qt or OCCT? What does a cut through the model cost? | `window_layer`, only in the builds with the window. Shows a window for some seconds |
| [common](common/png.hpp) | A PNG writer for the others | - |

Some of these tests measure time. They run alone, and can fail if the computer is busy.
