# PlaneGCS

FreeCAD's 2D constraint solver, licensed LGPL-2.1-or-later.

- Source: https://github.com/FreeCAD/FreeCAD, tag `26.3`, commit `bdfd04f951df2520c80ef7229a83e37b1d89d4a2`,
  folder `src/Mod/Sketcher/App/planegcs`
- The files in `App/planegcs` are **unmodified**. Do not edit them; report problems to FreeCAD.
- `SketcherGlobal.h` and `shim/` are small stand-ins for the FreeCAD headers the solver expects.
  `shim/boost_graph_adjacency_list.hpp` is FreeCAD's own.

To update: replace the files from a newer FreeCAD release, change the commit above, and run the S5 test.
