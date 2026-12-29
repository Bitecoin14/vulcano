# tests

```
ctest --test-dir ~/build/linux -R "^cad_|^cli_"      # the quick ones, a few seconds
ctest --test-dir ~/build/linux                       # all of them
ctest --test-dir ~/build/linux-gui -R "^gui_"        # the window. Needs a screen or xvfb-run
```

On Windows, the folders are `build\windows` and `build\windows-gui`.

| File | What it tests | Name in ctest |
|---|---|---|
| [expression_test.cpp](expression_test.cpp) | Expressions with units, texts, starting other programs | `cad_base` |
| [sketch_test.cpp](sketch_test.cpp) | Sketches against answers worked out by hand, and 400 random ones | `cad_sketch`, `cad_sketch-random` |
| [commands_test.cpp](commands_test.cpp) | Basic shapes, every command, messages, undo, and that only what changed is calculated | `cad_geometry`, `cad_commands` |
| [solids_test.cpp](solids_test.cpp) | Extrude and revolve, sketches on faces | `cad_solids` |
| [bodies_test.cpp](bodies_test.cpp) | Parts with several bodies | `cad_bodies` |
| [exchange_test.cpp](exchange_test.cpp) | STEP, STL, zip files, damaged files | `cad_exchange`, `cad_exchange-damaged` |
| [files_test.cpp](files_test.cpp) | Our own files, older versions, links, recovery after a crash | `cad_files` |
| [checks_test.cpp](checks_test.cpp) | Design checks, and the examples that AI programs are given | `cad_checks` |
| [pictures_test.cpp](pictures_test.cpp) | Pictures, compared with rays the test calculates itself, and finding geometry | `cad_pictures` |
| [perf_test.cpp](perf_test.cpp) | The recorder, the table of reactions, and the time and memory of each feature | `cad_perf` |
| [mcp_test.cpp](mcp_test.cpp) | The server for AI programs: protocol and permissions | `cad_mcp` |
| [mcp_stdio.cmake](mcp_stdio.cmake) | The same with the real program, as an AI program uses it | `cli_mcp` |
| [gui_test.cpp](gui_test.cpp) | The window, with mouse and keyboard | `gui_view`, `gui_tools`, `gui_panel`, `gui_files`, `gui_heat` |
| [architecture.cmake](architecture.cmake) | The rules for the code: who may use OCCT and Qt. Also that every file is explained, and that links in the documents work | `cad_architecture` |
| [ai/tasks.json](ai/tasks.json) | Tasks for AI models. `scripts/ai_eval.py` gives them to a model. The test only checks the tasks and their judge | `cli_ai_tasks` |

[CMakeLists.txt](CMakeLists.txt) also defines the tests `cli_...`, which run the real `vulcano` program with the files from `examples`. The names
`s1_...` to `s8_...` and a few others belong to [prototypes](../prototypes/README.md).

## How to write a test

- Compare with a formula or an answer you worked out by hand, never with what the program printed before. The program may have been wrong.
- Test the message as well when something must fail. It should name what is wrong.
- A refused command must leave the model as it was. `refused()` in `commands_test.cpp` checks that.
- The tag in square brackets, such as `[commands]`, decides to which test in ctest a case belongs.
