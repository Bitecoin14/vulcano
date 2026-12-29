# apps: the programs

The programs are thin. They read what the user wants, hand commands to a `Session`, and show the result. Everything about shapes is in
[src](../src/README.md).

| Folder | Program | For |
|---|---|---|
| [cli](cli/README.md) | `vulcano` | The command line and scripts. With `vulcano mcp` also the server for AI programs |
| [gui](gui/README.md) | `vulcano-gui` | The window. Only built with the presets `windows-gui` and `linux-gui`, because it needs Qt |
| [worker](worker/README.md) | `vulcano-worker` | Reads STEP files for the other programs. Not started by people |
| [bench](bench/README.md) | `vulcano-bench` | Measures speed for developers. Not a part of the finished product |

`vulcano-worker` must lie in the same folder as the others. The build takes care of that. [CMakeLists.txt](CMakeLists.txt) says what each
program is made of.
