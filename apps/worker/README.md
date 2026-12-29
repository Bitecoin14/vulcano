# apps/worker: reads STEP files

[main.cpp](main.cpp) is the program `vulcano-worker`. It reads one STEP file, writes the shape to another file, and ends.

**Why it exists:** a damaged STEP file can crash the geometry kernel. If that happens here, only this small program stops, and the user gets a
message. In the main program, all unsaved work would be lost.

`read_in_worker()` in `src/document/importing.cpp` starts it, with limits for time and memory. The result is a zip file with two parts:
`state.json` (names of the faces, notes, or an error text) and `body.bin` (the shape).
