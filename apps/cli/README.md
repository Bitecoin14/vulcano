# apps/cli: the command line

[main.cpp](main.cpp) is the whole program `vulcano`. `vulcano help` shows all commands and options.

| Command | What it does | What it calls |
|---|---|---|
| `run <script.json>` | Builds a part from a script | `Session::run_all()` |
| `check <file>` | Checks a part, or the links of an assembly or drawing | `check_model()`, `check_link()` |
| `convert <from> <to>` | From one file format to another | `load()`, `save()`, `export_step()`, `export_stl()` |
| `measure <file> <face or edge> [another]` | Sizes, distances and angles | `measure_items()` |
| `find <file> <query>` | Finds faces and edges by a description | `find_geometry()` |
| `render <file> <picture.png>` | Draws a picture | `scene()`, `draw()` |
| `profile <file> <report.html>` | Shows what took how long. Also writes `<report>.trace.json` for ui.perfetto.dev | `perf::to_html()`, `perf::to_trace_json()` |
| `recover <journal>` | Brings work back after a crash | `Session::recover()` |
| `commands` | Prints all commands as JSON Schema | `schema()` |
| `mcp [file]` | Runs the server for AI programs | `mcp::Server` in `serve()` |

## The parts of main.cpp

- `parse()` reads the options into `Options`.
- `run()` chooses the command.
- `finish()` prints the result of a part, writes the files, and decides the exit code: 0 if everything is right, 1 if there is a problem,
  2 if the program was started without a command.
- `serve()` keeps the standard output for messages only, because the geometry kernel sometimes writes there as well.

With `--json`, the results are printed as JSON instead of text. The tests `cli_...` in `tests/CMakeLists.txt` run the real program.
