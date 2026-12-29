# File formats

Parts (`.vpart`), assemblies (`.vassembly`) and drawings (`.vdrawing`) are zip files. `model.json` in them is the model, as
readable text. Everything is written in mm and degrees.

| File in the zip | Contents |
|---|---|
| `model.json` | The model. Alone, without a zip, it can be opened as well |
| `assets/<feature>.step`, `.stl` | Imported files. They can't be calculated again, so they are part of the document |
| `thumbnail.png` | A small picture for file managers, 256 x 256 pixels. Only in parts that have a shape |
| `cache/state.json`, `cache/<body>.bin` | Finished shapes of a part, only to open it faster. Deleting them loses nothing |

The cache is only used if the program version, the kernel version and the whole history of a body match. Otherwise everything is
calculated from `model.json`.

## The same in all three

| Key | Meaning |
|---|---|
| `format`, `format_version` | `vulcano-part`, `vulcano-assembly` or `vulcano-drawing`; now version 3 |
| `id` | Stays the same for all versions of a document. Links use it |
| `standards` | Profile, version of the standards pack, and the edition of every standard. A document keeps its editions |
| `info` | Number, title, revision, author, and for parts material and density |
| `units` | Always mm and degrees |
| `naming_version` | Only in parts: the version of the rules that name faces and edges |
| `counters`, `next_id` | For automatic names and numbers. Never reused, so that a reference can't hit the wrong thing |

**A link** has the ID of the document, its path relative to the file with the link, and its revision. So the program can tell whether a
file is missing, is a different one with the same name, or has changed.

## Parts

`parameters` have a name and an expression. `features` are in order, each with a number, name, type and `args`, which are the values of
the command that made it (`vulcano commands` lists them all). Some have more:

- `picked`: the edges that a fillet or chamfer was given, described by their faces, position and length;
- `placed`: where the shapes of a sketch were after it was last solved;
- `asset`: the imported file.

`checks` are the design checks: each has a name and the `args` of the command `set_check` that made it. Results are never stored.

## Assemblies

`components` have a link, a position (`origin`, and the directions `x` and `y`) and can be `fixed`. `joints` name two components, a face
on each, and a type.

## Drawings

A drawing links to one `model`. `sheets` contain `views` and `dimensions`. A dimension only names the faces it measures and never stores
a value, so it can't be wrong. The `state` is always `draft` until the rules are checked against the standards.

## New versions

| Version | Change |
|---|---|
| 2 | Standards, links and face names as described here |
| 3 | Parts have `checks` |

`upgraded()` in `src/document/linked.cpp` brings older files up to date, and each step needs a test with a file in the old format. Files
from a newer version of the program are refused with a message.
