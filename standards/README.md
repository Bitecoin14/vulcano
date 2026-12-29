# standards: data from standards

Vulcano will make drawings that follow ISO standards. Everything that comes from a standard is kept here as data, with its source, and never in
the code. So a new edition can be added without changing the program.

| File | What is in it |
|---|---|
| [iso/pack.json](iso/pack.json) | The ISO standards that matter for Vulcano, with their editions. Values and rules come later, with the drawings |

`"verified": false` means that nobody has compared the entry with the document itself yet. At the moment this is true for all of them.

The pack becomes a part of the program when it is built (`src/document/standards_pack.cpp.in`). Every part stores the editions it was made with.
`src/document/standards.cpp` reads both, and `vulcano check` says if they differ.

**Never copy texts, tables or figures from a standard.** ISO doesn't allow it. The plan is in
[docs/plan/STANDARDS.md](../docs/plan/STANDARDS.md).
