# Vulcano

[![CI](https://github.com/Bitecoin14/vulcano/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Bitecoin14/vulcano/actions/workflows/ci.yml)

An open-source parametric 3D CAD program for Windows and Linux: parts, assemblies and technical drawings that follow ISO standards.
Fast, compact, compatible with other programs, and easy for AI tools to use. Free for everyone, for any purpose: no paid version, no
account, no internet needed.

**Status:** early development, no release yet. A command-line program builds parts from a script, draws pictures of them, and reads and
writes STEP and STL. AI programs can use it through MCP. A first [window](docs/M3-STATUS.md) works, but can't
draw sketches yet. Drawings and assemblies come later, see the [plan](PLAN.md).

## Example

```json
[
  { "cmd": "box", "name": "plate", "size": ["100 mm", "50 mm", "10 mm"] },
  { "cmd": "hole", "diameter": 8, "at": [50, 25, 10] },
  { "cmd": "fillet", "radius": 3, "edges": [{ "between": ["plate/top", "plate/left"] }] }
]
```

```
vulcano run plate.json --step plate.step --save plate.vpart
```

Every result is checked by separate code before it is saved, and an exported STEP file is read back and compared with the model.
[More examples, and what works now](docs/M1-STATUS.md)

## Use it with AI

`vulcano mcp --allow <folder>` is a server for every AI program that supports MCP, including free ones on your own computer. The AI builds
parts, measures and looks at them, and checks them against the sizes you asked for. It only reaches the folders you allow.
[How to set it up](docs/M2-STATUS.md)

## Build

| System | You need | Build and test |
|---|---|---|
| Windows 10 or 11 | Visual Studio with C++ (the free Community edition is enough), or its Build Tools, and [vcpkg](https://github.com/microsoft/vcpkg) in `C:\src\vcpkg` | `scripts\build.ps1` |
| Ubuntu 24.04 | `sudo scripts/setup-ubuntu.sh $USER` once, which installs the compiler and vcpkg | `mkdir -p ~/build && scripts/build.sh linux` |

The first build also builds the libraries, which takes 15 to 30 minutes or more. After that, it takes a few minutes. This makes the
command-line program. For the window as well, use `scripts\build.ps1 -Preset windows-gui` or `scripts/build.sh linux-gui`.

## Documents

- [Plan](PLAN.md), [features](docs/plan/FEATURES.md) and [user interface](docs/plan/UI.md)
- [Standards](docs/plan/STANDARDS.md), [performance](docs/plan/PERFORMANCE.md), [file format](docs/FILE-FORMAT.md) and [research](docs/plan/RESEARCH.md)
- [Results of the prototypes](docs/M0-RESULTS.md)
- **[How Vulcano works](docs/ARCHITECTURE.md): what happens where, step by step.** Every folder also has a README that explains its files,
  starting with [src](src/README.md) and [apps](apps/README.md)
- [Rules for changing the code](AGENTS.md), for people and AI tools
- [How to contribute](CONTRIBUTING.md), [security](SECURITY.md) and [code of conduct](CODE_OF_CONDUCT.md)

## Licence

LGPL-2.1-or-later, see [LICENSE](LICENSE). `third_party/` contains two solvers from the FreeCAD project under their own licences.
