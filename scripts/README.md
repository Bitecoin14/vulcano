# scripts

| File | What it does | When you need it |
|---|---|---|
| [build.ps1](build.ps1) | Builds and tests on Windows | Always on Windows |
| [build.sh](build.sh) | Builds and tests on Linux | Always on Linux |
| [setup-ubuntu.sh](setup-ubuntu.sh) | Installs compiler, tools and vcpkg on Ubuntu 24.04 | Once |
| [build-libs.sh](build-libs.sh) | Builds only the libraries on Linux, for both presets | If you want to do the long part beforehand |
| [bench.py](bench.py) | Measures speed, memory and size, and compares two builds. `window` measures the window | Before and after making something faster |
| [bench_report.html](bench_report.html) | Template for the report of `bench.py` | - |
| [ai_eval.py](ai_eval.py) | Gives the tasks in `tests/ai` to an AI model and judges the parts it makes | After changing tools or texts for AI programs |
| [measure-size.sh](measure-size.sh) | Measures size and start-up time of a program with everything in it | Rarely |

The Python scripts only need Python's standard library. Each one explains its options at its top.
