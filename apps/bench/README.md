# apps/bench: measures speed

[main.cpp](main.cpp) is the program `vulcano-bench`. It contains a list of typical jobs, such as "drill 200 holes" or "open a part with 50
features".

```
vulcano-bench list            # the names of all jobs
vulcano-bench run holes_200   # runs one, and prints a line of JSON
```

Usually `scripts/bench.py` starts it. It runs two builds in turn and compares them, so that a slow moment of the computer doesn't count as a
slower program. Every job gets a process of its own, because its highest memory use could not be told apart otherwise.

To add a job, add an entry to the list in `main.cpp`. A job consists of a preparation, which is not measured, and the work itself.
