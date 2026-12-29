# src/commands: changing a part

Everyone who changes a part does it through a `Session`: scripts, the window and AI programs.

| File | What is in it |
|---|---|
| [session.hpp](session.hpp), [session.cpp](session.cpp) | `Session`: runs commands, undo and redo, recovery |
| [journal.hpp](journal.hpp), [journal.cpp](journal.cpp) | `Journal`: the file with all steps since the last save |
| [describe.hpp](describe.hpp), [describe.cpp](describe.cpp) | A part as JSON for people and AI programs: `describe_model()`, `check_model()`, `measure_items()` |

## What happens in one step

`run()` takes one command and `run_all()` a list. Both call `step()`:

1. Files that are named in the commands are read (`embed_file()`), so that nothing depends on them later.
2. The commands are written to the journal.
3. The document is copied, and `apply()` makes the changes in the copy.
4. `rebuild()` calculates the copy.
5. If something that was changed in this step doesn't work, the copy is thrown away. Nothing has happened to the real document. Problems in
   other features are returned as warnings.
6. Otherwise the old document goes to the list for undo, and the copy takes its place.
7. The journal gets a mark that the step is done.

A list of commands is one step: either all of them are applied, or none.

## Undo

Undo keeps older documents. They share all shapes that did not change, so they need little memory. When all steps together need more than 1 GB,
the oldest are forgotten. The last step can always be undone.

## The journal

One line of JSON for each entry, written to the disk at once. The first line holds the whole document. A step without its "done" mark was
running when the program ended, so `recover()` leaves it out. After saving, `saved()` starts a new journal.

Tests: `tests/commands_test.cpp`, and for the journal `tests/files_test.cpp`.
