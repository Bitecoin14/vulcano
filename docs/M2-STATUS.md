# M2 status: access for AI

M2 lets AI programs build and check parts. What it must achieve is in [PLAN.md](../PLAN.md), section 11: *an AI client builds a
dimensioned bracket from text, passes its checks and recovers from a failed step.*

**Status on 2026-12-29: all planned features are written, and the tests pass on Windows and Linux.** In
the automatic test for the milestone, a script plays the part of the AI: it makes three mistakes on purpose, reads the messages, corrects
them and passes its seven checks. A real model, Claude Sonnet 5.6, solved all 17 tasks in `scripts/ai_eval.py`, see below.

## Connect an AI program

Any program that supports MCP over standard input and output works, and Vulcano never needs a paid one. Most have a settings file with a
list like this:

```json
{
  "mcpServers": {
    "vulcano": { "command": "C:/path/to/vulcano.exe", "args": ["mcp", "--allow", "C:/Users/me/Parts", "--ask"] }
  }
}
```

| Option | Effect |
|---|---|
| a `.vpart` file | Opens it at the start |
| `--allow <folder>` | Files in this folder can be opened and saved. Can be given several times. **Without it, no file can be touched** |
| `--automatic` | Default. The AI changes the model without asking. Every change can be undone |
| `--ask` | The user confirms every change, file and new model. The AI program must be able to show questions |
| `--read-only` | The AI can look, measure and try things out, but change nothing |

In every mode, a file that the server did not write itself is only replaced if the AI explicitly says so (`replace`), and unsaved work
is only thrown away if it explicitly says so (`discard_changes`). There is no tool that runs programs or code, and no network access.

## Tools

| Tool | Purpose |
|---|---|
| `describe_model` | Features with their values and problems, parameters, bodies with the names of their faces, design checks |
| `find_geometry` | Faces and edges by description: "holes of 8 mm", "inside corners", "the highest flat face" |
| `list_commands` | All commands; with names also their values and an example that works |
| `apply_commands` | Several commands as one undo step, all or nothing. `dry_run` only tries them |
| `measure` | Size, volume, mass, overlapping bodies; faces and edges; distances, angles and spacing |
| `run_checks` | Sound geometry, and all design checks |
| `render_view` | PNG pictures from 11 directions, with numbered faces, dimensions, hidden edges, highlights and zoom |
| `get_performance` | Which work and which features took the most time |
| `import_file`, `export_file`, `new_model` | `.vpart`, STEP and STL in the allowed folders |

`check_standards` from the plan comes with the standards in M5. Working in the open window comes in M3 (AI-07 and AI-09).

## Without AI

```
vulcano find bracket.vpart "{\"what\": \"faces\", \"kind\": \"hole\", \"diameter\": 8}"
vulcano render bracket.vpart bracket.png --view iso --labels --dimensions
```

**Design checks** are rules that a part must meet, stored in the part itself:

```json
{ "cmd": "set_check", "name": "fits_the_printer", "measure": "size", "at_most": "200 mm" }
{ "cmd": "set_check", "name": "bolt_spacing", "measure": "spacing", "of": ["bolts.1/side", "bolts.2/side"], "equals": 55 }
```

`vulcano check` and `vulcano run` show which ones fail, and end with code 1. They never prevent saving: a part may be unfinished.

## How it works

- **Pictures need no graphics card and no display.** They are drawn by about 600 lines of our own code in `src/render`, so the virtual
  screen and OCCT's EGL option from [M0](M0-RESULTS.md) are not needed. Windows and
  Linux draw exactly the same picture: 66 were compared, and a test watches the most delicate one.
- **Dimensions in pictures come from the exact geometry,** not from the triangles that are drawn. A test had shown 119.953 mm instead of 120.
- **Two generations of MCP:** the version of 2026-07-28, which has no handshake, and the four before it.
- **An approval is only valid once, and only for exactly what was shown** to the user.
- **Requests are handled one after the other.** A running one can't be cancelled yet.

## Speed

A part with 50 features, on the same computer. "Before" is the first version of M2.

| | Linux, before | Linux, now | Windows, now |
|---|---|---|---|
| Search for edges | 81 ms | 2 ms | 3 ms |
| Draw a picture with labels | 303 ms | 150 ms | 165 ms |
| Save, now with a picture for file managers | 318 ms | 24 ms | 38 ms |

The same volume was calculated again for every question. Now every shape remembers its measures.

Compared with M1 (Linux, `scripts/bench.py`): saving takes 24 ms instead of 81 although it also draws a picture, and exports are faster,
STEP by 36% and STL by 46%. Changing and building parts takes the same time as before.

The first version of the preview looked harmless here, 83 ms instead of 80, but GitHub's machine measured 31% more. The mesh for it had
used up everything that was saved elsewhere. The preview now uses larger steps on round faces, which can't be seen at its size.

## Tests

`tests/mcp_test.cpp` has the goal of the milestone, both generations of the protocol, all three modes, and attempts to get out of the
allowed folders (`..`, links, similar names, device names, and files named inside commands). `cli_mcp` talks to the real program.
`tests/pictures_test.cpp` compares pictures with rays shot at the exact model, from all 11 directions.

## How well do AI models do?

`tests/ai/tasks.json` has 17 tasks, such as "make a flange with six holes". The checks were worked out by hand, and the model never sees
them. Some tasks change a parameter afterwards and check the part again.

| Model | Effort | Attempts passed |
|---|---|---|
| Claude Sonnet 5.6, through Claude Code, 2026-12-29 | medium | 34 of 34, two per task |

So few attempts can't show small weaknesses, and free models have not been measured yet. Vulcano refused
3 calls. In two of them, a length and a plain number were mixed in a sum, such as "60 - 1.5 * spacing". The help texts now explain this,
but it has not been measured whether that helps.

With a free model on your own computer, for example with [Ollama](https://ollama.com):

```
python scripts/ai_eval.py run --program build/windows/bin/vulcano.exe --model <name>
```

This refuses to send anything to another computer. With Claude Code and a Claude plan:

```
python scripts/ai_eval.py claude --program build/windows/bin/vulcano.exe
```

This sends the tasks and the parts made for them to Anthropic, and uses up some of the plan's allowance. Nobody needs it to build or use
Vulcano. `selftest` checks the tasks and the judge without a model, and is part of the tests.

## Known problems

- **Avast may keep Vulcano from writing pictures into personal folders on Windows,** while other files work. It happened to
  `vulcano render` in a folder on the desktop; PowerShell could write there. The likely reason is its protection of documents and
  pictures, but its log does not say so. Another folder works, and the message suggests that. Signing (M4) may help.
- The problems in [M1-STATUS.md](M1-STATUS.md) still apply.

## Next steps

1. Measure one or two free models with `ai_eval.py`, and improve texts and tools where they fail.
2. M3: the window, see [M3-STATUS.md](M3-STATUS.md).
