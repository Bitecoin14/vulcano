# src/document: the part

The heart of the program. A `Document` is a list of steps with parameters, and this folder turns it into bodies, files and answers.

| File | What is in it |
|---|---|
| [document.hpp](document.hpp) | **Start here.** `Document`, `Feature`, `Body`, and what can be done with them |
| [document.cpp](document.cpp) | `rebuild()`: calculates what is out of date. `pick_edges()`. `save()` and `load()` |
| [definitions.hpp](definitions.hpp), [definitions.cpp](definitions.cpp) | The table of all commands: names, values, types, help texts and examples. `validate()` and `resolve()` use it |
| [sketches.hpp](sketches.hpp), [sketches.cpp](sketches.cpp) | Sketch features: from JSON to `src/sketch` and back, and the solids made from them |
| [importing.hpp](importing.hpp), [importing.cpp](importing.cpp) | Import features: puts the file into the part, and reads STEP in `vulcano-worker` |
| [costs.cpp](costs.cpp) | What each feature costs in time and memory, for the heatmaps. Declared in `document.hpp` |
| [checks.cpp](checks.cpp) | Design checks, such as "the mass is at most 2 kg". Declared in `document.hpp` |
| [query.hpp](query.hpp), [query.cpp](query.cpp) | `find_geometry()`: finds faces and edges by a description, such as "holes of 8 mm" |
| [scene.hpp](scene.hpp), [scene.cpp](scene.cpp) | Prepares a part for `src/render`, and makes the small picture in the file |
| [linked.hpp](linked.hpp), [linked.cpp](linked.cpp) | The file formats of assemblies and drawings, links between files, and updating files from older versions |
| [standards.hpp](standards.hpp), [standards.cpp](standards.cpp) | Which editions of standards a document follows |
| [standards_pack.cpp.in](standards_pack.cpp.in) | Template. CMake puts `standards/iso/pack.json` into it, so that the pack is a part of the program |
| [zip.hpp](zip.hpp), [zip.cpp](zip.cpp) | Our files are zip archives. The same content always gives the same bytes |

## How `rebuild()` works

1. `prepare()` goes through all features. It calculates the values, finds out which body each feature reads and changes, and makes its
   fingerprint: the feature's own values together with the fingerprints of the bodies it reads. Sketches that don't lie on a body are solved
   here.
2. `outdated()` compares the new fingerprints with the old ones, and returns which features must be calculated.
3. The features are calculated in order. Cuts and holes that follow each other on the same body go into one operation (`cut_run()`).
   All others go through `build()`.
4. If a feature fails, it gets a `problem`, and the next one continues with the body from before.

Features that were cut together have no shape of their own (`combined`). If one is needed later, it is calculated then.

## Types of values

`ParamType` in `definitions.hpp` says what a value may be. Lengths can be numbers in mm or expressions. `validate()` checks the form, without
calculating anything. `resolve()` replaces expressions by numbers.

## A new command

1. Add it to `definitions()`, with help texts that also make sense to an AI program, and an example to `example()`.
2. If it is a feature: say what it does in `build()` in `document.cpp`. If not: in `apply()` in `src/commands/session.cpp`.
3. Add one example that works and one that must fail to `tests/commands_test.cpp`. A test fails if a command has none.

The command line, the AI server and the window then have it as well, without any change there. Only its button is added by hand, in
`apps/gui/window.cpp`.

The file format is described in [docs/FILE-FORMAT.md](../../docs/FILE-FORMAT.md).
