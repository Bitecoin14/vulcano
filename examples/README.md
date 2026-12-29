# examples

Scripts that `vulcano run` can build. The window shows them on its start page, and the tests build them every time.

| File | What it shows |
|---|---|
| [bracket.json](bracket.json) | An angle bracket: parameters, boxes that become one body, holes, a fillet, a chamfer, and design checks |
| [flange.json](flange.json) | A flange: sketches with constraints, revolve, and four holes on a circle whose size is calculated from parameters |

```
vulcano run examples/bracket.json --step bracket.step --save bracket.vpart
vulcano render bracket.vpart bracket.png --labels --dimensions
```

A script is a list of commands. `vulcano commands` prints all of them with their values. Comments with `//` are allowed.
