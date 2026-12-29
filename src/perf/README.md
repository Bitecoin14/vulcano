# src/perf: where the time goes

Vulcano records how long every larger operation takes, all the time. This costs almost nothing, and shows which step of a part is slow.

| File | What is in it |
|---|---|
| [perf.hpp](perf.hpp) | `Zone` measures from where it is made until the end of its block. `Recorder` keeps the results. `Series` turns long rows of short operations, such as pictures, into one entry per second |
| [perf.cpp](perf.cpp) | Reading what was recorded, and the output as a trace for <https://ui.perfetto.dev> |
| [perf_report.hpp](perf_report.hpp), [perf_report.cpp](perf_report.cpp) | `to_html()` makes the page with the heatmaps, `summarise()` a short list for AI programs, `activity()` the numbers for the last minute in the window |
| [reactions.hpp](reactions.hpp) | `Reactions` counts how quickly the window answered, by kind of action. A table of fixed size |

## How to use it

```cpp
perf::Zone zone(perf::Subsystem::Fillet, feature_id); // ends with the block
```

`vulcano profile script.json report.html` writes the page. It is one file and loads nothing from the internet.

## How it works

- Every thread writes into a ring of its own with 4096 places. So threads never wait for each other, and the oldest entries are overwritten.
- Operations that took longer than a second are kept in a list as well, so that they are not lost.
- Use zones for whole operations, never inside a loop that runs thousands of times.
- While the view turns, there are 60 pictures a second. One entry for each would push everything else out of the ring after a minute, so
  `Series` adds them up. Its entries get a thread number of their own, because they lie across the time of other operations.
- Zones lie inside each other: "Commands" contains "Fillets". The report counts time only for the innermost one.
