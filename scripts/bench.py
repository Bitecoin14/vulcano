#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Speed, memory and size across commits (feature PF-03). Uses only Python's standard library.

bench.py measure --build DIR --commit ID --out new.json [--base DIR --base-commit ID --base-out old.json]
    Runs all benchmarks. With two builds, both run in turn on this machine, and whatever seems slower is measured again.
bench.py compare old.json new.json
    Prints a table. Ends with 1 if something got more than 10% slower or a budget is exceeded.
bench.py report --history DIR --out report.html
    Heatmaps of the last 50 results in a folder.
bench.py window --program PATH/vulcano-gui [--part FILE.vpart] [--cores N] [--out result.json]
    Drives the real window, without anybody touching it, and compares it with the limits. Needs a screen. Ends with 1 if one is exceeded.
    --cores 2 stands for an old laptop: only the last 2 processor cores may be used, which are the slowest ones where cores differ.
"""
import argparse
import json
import os
import pathlib
import platform
import statistics
import subprocess
import sys
import tempfile
import time

WARN, FAIL = 0.05, 0.10
NOISE_MS = 0.05  # differences below this are never reported
INSTALLED_MB = 150  # docs/plan/PERFORMANCE.md; counts the programs and libraries that would be installed
WINDOW = [  # docs/plan/PERFORMANCE.md and docs/plan/UI.md
    ("Start to usable window", "ms", 1500, lambda r: r["start_ms"]),
    ("Memory, empty part", "MB", 200, lambda r: r["empty_part_mb"]),
    ("Highlight under the mouse", "ms", 16, lambda r: r["highlight"]["p95_ms"]),
    ("One picture while turning", "ms", 1000 / 60, lambda r: r["turning"]["p95_ms"]),
    ("Preview after a change", "ms", 100, lambda r: r["preview"]["median_ms"]),
    ("Opening the heatmaps", "ms", 100, lambda r: r["heatmaps_first_ms"]),
    ("Pictures while nothing happens", "", 0, lambda r: r["pictures_while_idle"]),
    ("Growth over 100 more panels", "MB", 10, lambda r: r["after_every_50_panels_mb"][3] - r["after_every_50_panels_mb"][1]),
]
EXE = ".exe" if platform.system() == "Windows" else ""


def full_speed(process):
    """Windows moves programs without a visible window to the economical cores of the processor, where they take twice as long, and not
    always. This asks for the fast ones. Other systems, and versions of Windows without this function, need nothing."""
    if platform.system() != "Windows":
        return
    import ctypes

    class PowerThrottling(ctypes.Structure):  # PROCESS_POWER_THROTTLING_STATE
        _fields_ = [("version", ctypes.c_ulong), ("control", ctypes.c_ulong), ("state", ctypes.c_ulong)]

    set_information = ctypes.windll.kernel32.SetProcessInformation
    set_information.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_ulong]
    wish = PowerThrottling(1, 1, 0)  # version 1; we decide about the speed (1); and it is not to be lowered (0)
    set_information(int(process._handle), 4, ctypes.byref(wish), ctypes.sizeof(wish))  # 4: ProcessPowerThrottling


def run(build, name):
    with subprocess.Popen([str(build / "bin" / ("vulcano-bench" + EXE)), "run", name], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as process:
        full_speed(process)
        out, err = process.communicate(timeout=600)
    if process.returncode:
        sys.exit(f"The benchmark {name} failed in {build}: {err.strip() or 'code ' + str(process.returncode)}")
    return json.loads(out)


def sizes(build):
    """Bytes of the programs, of their shared libraries, and of our own modules before linking."""
    out = {}
    for f in sorted((build / "bin").iterdir()):
        if f.name in ("vulcano" + EXE, "vulcano-worker" + EXE) or f.suffix == ".dll":
            out["installed/" + f.name.removesuffix(".exe")] = f.stat().st_size
    for f in sorted((build / "src").glob("*cad_*")):
        if f.suffix in (".a", ".lib"):
            out["module/" + f.stem.removeprefix("lib").removeprefix("cad_")] = f.stat().st_size
    return out


def build_times(build):
    """Seconds per source file, from Ninja's own log. Only files of this project."""
    out, log = {}, build / ".ninja_log"
    for line in log.read_text(encoding="utf-8").splitlines()[1:] if log.exists() else []:
        start, end, _, target, _ = line.split("\t")
        if target.startswith(("src/", "apps/", "tests/")) and target.endswith((".o", ".obj")):
            folder, _, file = target.partition(".dir/")
            name = folder.split("/CMakeFiles/")[0] + "/" + file.rsplit(".", 1)[0]
            out[name] = (int(end) - int(start)) / 1000  # the last entry counts
    return out


def measure(args):
    builds = {"new": pathlib.Path(args.build)}
    if args.base:
        builds["old"] = pathlib.Path(args.base)
    lists = {k: subprocess.run([str(b / "bin" / ("vulcano-bench" + EXE)), "list"], capture_output=True, text=True, check=True).stdout.split() for k, b in builds.items()}
    seen = {k: {} for k in builds}

    def rounds(name, count):
        for i in range(count):
            order = [k for k in builds if name in lists[k]]
            for k in order if i % 2 else reversed(order):  # neither build is always first
                seen[k].setdefault(name, []).append(run(builds[k], name))

    def value(k, name, field):
        return statistics.median(r[field] for r in seen[k][name])

    for name in lists["new"]:
        if args.only and name not in args.only:
            continue
        rounds(name, args.rounds)
        if "old" in builds and name in lists["old"] and slower(value("old", name, "ms"), value("new", name, "ms")) > WARN:
            rounds(name, 2 * args.rounds)  # certain, or only noise?
        print(name, "  ".join(f"{k} {value(k, name, 'ms'):.2f} ms" for k in builds if name in seen[k]), file=sys.stderr)

    for k, commit, file in (("new", args.commit, args.out), ("old", args.base_commit, args.base_out)):
        if k not in builds or not file:
            continue
        results = {}
        for name, all_runs in seen[k].items():
            results[name] = {"help": all_runs[0]["help"], "ms": value(k, name, "ms"), "peak_mb": value(k, name, "peak_mb")}
            if all("instructions" in r for r in all_runs):
                results[name]["instructions"] = value(k, name, "instructions")
        data = {"commit": commit, "time": int(time.time()), "system": platform.system(), "results": results, "sizes": sizes(builds[k]), "build_seconds": build_times(builds[k])}
        pathlib.Path(file).write_text(json.dumps(data, indent=1) + "\n", encoding="utf-8")


def slower(old, new):
    """The change as a share of the old value; 0 if it is too small to measure."""
    return 0 if abs(new - old) < NOISE_MS or old <= 0 else new / old - 1


def compare(args):
    old, new = (json.loads(pathlib.Path(p).read_text(encoding="utf-8")) for p in (args.old, args.new))
    failed, rows = [], []
    for name, n in new["results"].items():
        o = old["results"].get(name)
        if not o:
            rows.append((name, "-", f"{n['ms']:.2f}", "new", f"{n['peak_mb']:.0f}"))
            continue
        change = slower(o["ms"], n["ms"])
        text = f"{change:+.1%}"
        if change > FAIL:
            failed.append(f"{name} is {change:.0%} slower")
            text += " **too slow**"
        elif change > WARN:
            text += " slower"
        rows.append((name, f"{o['ms']:.2f}", f"{n['ms']:.2f}", text, f"{o['peak_mb']:.0f} to {n['peak_mb']:.0f}"))
    installed = [sum(v for k, v in d["sizes"].items() if k.startswith("installed/")) / 1e6 for d in (old, new)]
    if installed[1] > INSTALLED_MB:
        failed.append(f"the programs need {installed[1]:.0f} MB, and the budget is {INSTALLED_MB} MB")
    print("| Benchmark | Before, ms | Now, ms | Change | Memory, MB |\n|---|---|---|---|---|")
    for r in rows:
        print("| " + " | ".join(r) + " |")
    print(f"\nPrograms: {installed[0]:.1f} to {installed[1]:.1f} MB")
    if failed:
        print("\n**Problems:** " + "; ".join(failed) + ".")
    return 1 if failed else 0


def use_cores(count):
    """For this program and those that it starts."""
    last = range(max(0, os.cpu_count() - count), os.cpu_count())
    if platform.system() != "Windows":
        return os.sched_setaffinity(0, last)
    import ctypes

    kernel = ctypes.windll.kernel32
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    kernel.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    if not kernel.SetProcessAffinityMask(kernel.GetCurrentProcess(), sum(1 << i for i in last)):
        sys.exit("Windows did not allow to limit the processor cores.")


def window(args):
    if args.cores:
        use_cores(args.cores)
    program = [str(pathlib.Path(args.program).resolve()), "--measure"]
    runs = []
    with tempfile.TemporaryDirectory() as folder:
        out = pathlib.Path(folder) / "result.json"
        for _ in range(4):
            subprocess.run([*program, str(out), *([args.part] if args.part else [])], check=True, timeout=120)
            runs.append(json.loads(out.read_text(encoding="utf-8")))
    runs = runs[1:]  # the first start after a build is much slower on Windows, because the virus scanner looks at the program
    if args.out:
        pathlib.Path(args.out).write_text(json.dumps(runs, indent=1) + "\n", encoding="utf-8")
    print(f"{runs[0]['graphics']}, {runs[0].get('triangles', 0)} triangles. The middle of three runs counts, because one alone can hit a slow moment.\n")
    print("| | Now | Lowest to highest | Limit | |\n|---|---|---|---|---|")
    failed = 0
    for name, unit, limit, value in WINDOW:
        if name.startswith("Preview") and "preview" not in runs[0]:
            continue
        values = sorted(value(r) for r in runs)
        failed += values[1] > limit
        print(f"| {name} | {values[1]:.4g} {unit} | {values[0]:.4g} to {values[2]:.4g} | {limit:.4g} {unit} | {'**too much**' if values[1] > limit else 'good'} |")
    return 1 if failed else 0


def report(args):
    files = [json.loads(p.read_text(encoding="utf-8")) for p in pathlib.Path(args.history).glob("*.json")]
    files = sorted(files, key=lambda d: (d["time"], d["commit"]))[-50:]
    if not files:
        sys.exit("There are no results in this folder.")
    page = pathlib.Path(__file__).with_name("bench_report.html").read_text(encoding="utf-8")
    data = json.dumps(files, separators=(",", ":")).replace("<", "\\u003c")
    pathlib.Path(args.out).write_text(page.replace("/*DATA*/[]", data), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="what", required=True)
    m = sub.add_parser("measure")
    m.add_argument("--build", required=True), m.add_argument("--commit", required=True), m.add_argument("--out", required=True)
    m.add_argument("--base"), m.add_argument("--base-commit", default="base"), m.add_argument("--base-out")
    m.add_argument("--rounds", type=int, default=3), m.add_argument("--only", nargs="*")
    c = sub.add_parser("compare")
    c.add_argument("old"), c.add_argument("new")
    r = sub.add_parser("report")
    r.add_argument("--history", required=True), r.add_argument("--out", required=True)
    w = sub.add_parser("window")
    w.add_argument("--program", required=True), w.add_argument("--part"), w.add_argument("--cores", type=int), w.add_argument("--out")
    args = parser.parse_args()
    return {"measure": measure, "compare": compare, "report": report, "window": window}[args.what](args) or 0


if __name__ == "__main__":
    sys.exit(main())
