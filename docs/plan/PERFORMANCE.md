# Performance visibility plan

Goal: at any moment, a user, developer or AI can see **what is using time, memory, graphics or disk space, and why**.

There are three layers:

| Layer | Who it is for | When it runs |
|---|---|---|
| 1. Built-in heatmaps | Users, developers, AI | Always, in every build |
| 2. CI heatmaps | Developers | Every pull request and nightly |
| 3. Specialist profilers | Developers | When layers 1 or 2 point to a problem |

## 1. Built-in heatmaps

### Views

| View | Shows | Question it answers |
|---|---|---|
| **Feature heatmap** (PF-05) | Feature tree coloured by rebuild time, memory or triangle count | Which step makes my part slow? |
| **Activity heatmap** (PF-06) | Subsystems (rows) against time (columns) | What is the program doing now? |
| **Model heatmap** (PF-07) | Faces of the 3D model coloured by meshing time or triangle count | Which area is heavy? |
| **Analysis** (M8, M9) | Quality of the mesh on the part; time of each step of a test; memory of mesher and solver. Only while a test is open | Where is the mesh poor, and what takes so long? |
| **Memory map** | Blocks sized by use: shapes, meshes, cache, undo, graphics | Where did the memory go? |

Subsystem rows: interface, commands, sketch solver, booleans, fillets, other geometry, naming, meshing, rendering,
import/export, assembly solver, drawing views, standards checks, AI server, file saving.

- Colours use one light-to-dark scale that works for colour-blind users, always with the number shown.
- Clicking a hot cell opens the feature or command responsible.
- One compact status bar item shows current activity and memory.

**Limits to state in the interface:** the kernel processes most operations as a whole, so rebuild time belongs to
features, not faces. The model heatmap therefore shows only costs that can be measured per face.
Shared shapes are counted once, against the feature that created them.

### Recorder design

- Code is marked with zones: `PERF_ZONE(Fillet, featureId)`. The same mark feeds the built-in recorder and, in profiling
  builds, Tracy.
- Each thread writes to its own fixed-size ring buffer, so recording takes no locks and no growing memory.
- Zones cover whole operations, never inner loops.
- Recorded per zone: start, duration, thread, feature, result (done, failed, cancelled, from cache).
- Slow operations (over 1 s) are kept after the buffer wraps.
- **Release builds** track memory by category: cached shapes, meshes, undo history, graphics buffers, plus the
  process total. Anything unexplained is shown as "other", not hidden.
- **Profiling builds** track every allocation by zone. OCCT 8 removed its own allocation hook, so this uses our
  own allocator wrapper.
- Graphics time comes from OpenGL timer queries.

| Recorder budget | Limit |
|---|---|
| CPU overhead | under 1% (tested in M0, then in CI with the recorder on and off) |
| Memory | 8 MB |
| Network | none |

### Reports

`vulcano profile part.vpart` rebuilds the model without its cache and writes:

- a self-contained HTML page with the heatmaps, for people;
- a trace file that opens in Perfetto, for a detailed timeline;
- JSON, for the AI `get_performance` tool (M2). CI uses `scripts/bench.py` instead.

Reports stay on the user's machine. File, feature and parameter names can be removed before sharing.

## 2. Budgets

Starting targets, to be corrected with real measurements in M0. The reference machine and model files are fixed then.

| Measure | Budget |
|---|---|
| Cold start to usable window | 1.5 s |
| Interface response to any action | 100 ms; anything longer shows progress |
| View rotation, 1 million triangles | 60 fps on integrated graphics |
| View rotation, 1 million triangles, without a graphics card | 20 fps, simplified while turning |
| Highlight under the mouse | 16 ms |
| While nothing happens | No pictures drawn, under 1% of one processor core |
| Sketch drag, 100 constraints | 16 ms per step |
| Edit one feature in a 50-feature part | 300 ms |
| Open a 50 MB STEP file | 10 s, cancellable |
| Rotate a 500-component assembly | 60 fps on integrated graphics |
| Drag a joint, 100-component assembly | 30 fps |
| Update one exact drawing view, 200-face part | 2 s, in the background, with an instant preview |
| Check a drawing against the standards | 500 ms |
| Memory, empty document | 200 MB |
| Memory, 400 different parts, 1.5 million triangles | 500 MB |
| Memory, 500 components of 50 kinds | 350 MB |
| Download / installed size | 60 MB / 150 MB |
| AI `describe_model` on a 50-feature part | 50 ms |

Limits for drawing sketches, the new part tools and the heatmaps in the window are in [M3.1.md](M3.1.md), section 10.

**Analysis (M8, M9) has a limit of zero while it isn't used:** start, memory, editing, saving and file size stay the same within the noise of the
measurement, at most 1%. The benchmark `without_analysis` checks it with every change. Its own goals are in [M8.md](M8.md) and [M9.md](M9.md).

## 3. CI heatmaps

| Chart | Rows | Columns | Colour |
|---|---|---|---|
| Speed | Benchmarks | Last 50 commits | Change against the baseline |
| Memory | Benchmarks | Last 50 commits | Peak memory |
| Size | Libraries and modules | Releases and nightlies | Bytes, plus a treemap of the current build |
| Build time | Source files | Nightlies | Compile seconds |

**Benchmarks:** each solid feature on simple and hard inputs; 10, 50 and 200-feature parts; sketches with 20, 100 and 500
constraints; STEP read and write; meshing; naming lookups; save and open; cold start;
assemblies with 10, 100 and 500 components; drawing views; standards checks.

**Avoiding false alarms.** Shared CI machines are noisy, so:

- build both the main branch and the pull request, and run them alternately on the same machine;
- on Linux, also count instructions, which vary much less than time;
- compare medians of repeated runs and re-run suspicious ones before failing;
- never run timing benchmarks in parallel with each other; ordinary tests can be.

| Result | Action |
|---|---|
| Over 5% slower, confirmed | Comment on the pull request |
| Over 10% slower, confirmed | Fail, unless the reason is written down and approved |
| Over a size or memory budget | Fail |

The quick set should finish in a few minutes on each pull request. The full set runs nightly.

## 4. Specialist tools

None of these ship with the application, so their licences do not affect ours.

| Need | Windows | Linux | Notes |
|---|---|---|---|
| Timeline of zones, locks, graphics | Tracy | Tracy | Main tool. BSD-3. Version 0.15.1, December 2026 |
| Where CPU time goes (sampling) | samply, Visual Studio profiler | samply, perf with Hotspot | samply opens in the Firefox Profiler with flame graphs. On Windows it can record all processes |
| Memory allocations | Visual Studio Memory Usage, Windows Performance Analyzer | heaptrack | heaptrack also produces flame graph data |
| One graphics frame | RenderDoc | RenderDoc | Version 1.47, October 2026 |
| Binary size | SizeBench (MIT) | Bloaty (Apache-2.0) | SizeBench compares two builds. Bloaty's Windows support is marked experimental; its CSV output feeds our treemap |
| Compile time | vcperf (MIT) | ClangBuildAnalyzer | |
| Instruction counts | - | perf stat or Callgrind | For CI comparisons |
| Memory and thread errors | ASan | ASan, UBSan, TSan | |
| CI history | github-action-benchmark | same | Stores results on GitHub Pages. Bencher and CodSpeed are hosted alternatives |

**Tracy is never compiled into release builds.** It listens on the network and announces itself by default. Profiling builds
use its on-demand, localhost-only and no-broadcast options.

**To check when adopting:** samply's last tagged release is February 2025 and Bloaty's is May 2020, although both
repositories are active. Pin a known commit.

## 5. How a slowdown is handled

1. **Notice:** a heatmap, CI alert or user report shows a hot area.
2. **Reproduce:** save the model or script as a benchmark.
3. **Locate:** Tracy for order and waiting, samply for CPU, heaptrack or WPA for memory.
4. **Fix**, in this order: avoid the work, cache it, run it in the background, run it in parallel, then tune the code.
5. **Prove:** before and after figures in the pull request.
6. **Keep:** the benchmark stays in CI.

Rules: no optimisation is merged without a measurement, and none may change a result on a released drawing.
