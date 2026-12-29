# src/mcp: the server for AI programs

`vulcano mcp` lets AI programs build and measure parts. It speaks the Model Context Protocol: one JSON message per line on the standard input and
output. It opens no network connection. How to set it up is in [docs/M2-STATUS.md](../../docs/M2-STATUS.md).

| File | What is in it |
|---|---|
| [server.hpp](server.hpp), [server.cpp](server.cpp) | `Server`: the protocol. Reads messages, answers them, and asks the user for approval |
| [tools.hpp](tools.hpp), [tools.cpp](tools.cpp) | `Tools`: what an AI program can do. Eleven tools, such as `apply_commands` and `render_view` |
| [access.hpp](access.hpp), [access.cpp](access.cpp) | `Access`: which files may be read and written |

## The way of a request

`Server::run()` reads a line, `request()` checks its form, and `respond()` chooses the method. For a tool, `call()` asks for approval if needed.
Then `Tools::call()` checks the values against the table in `tools.cpp`, and runs the tool.

There are two generations of the protocol. Older clients begin with `initialize`, and the server can put a question to the user in between
(`ask_now()`). In the newest version, every request stands alone: the server answers "input required", and the client repeats the request
with the user's answer.

## Permissions

| Mode | What the AI may do |
|---|---|
| `ReadOnly` | Look, measure, and try commands without keeping the result |
| `Ask` | The user approves every change, and every file that is read or written |
| `Automatic` | Everything, but files only inside the allowed folders |

- Without `--allow <folder>`, no files can be read or written at all.
- **Every file name from outside must go through `Access::check()`**, also inside commands (`restrict_files()`). It follows links and `..`
  first, and then looks whether the file lies in an allowed folder.
- An approval counts for exactly one request, and only once.
- Files that the server did not write are only replaced if the request says so.

## A new tool

Add it to `definitions()` in `tools.cpp`, handle it in `Tools::run()`, and add a text to `question()` if it changes something. The values
are checked for you. Tests: `tests/mcp_test.cpp`, and `tests/mcp_stdio.cmake` with the real program.
