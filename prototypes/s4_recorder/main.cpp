// SPDX-License-Identifier: LGPL-2.1-or-later
//
// S4: is the always-on recorder cheap enough? Limits: under 1% time and 8 MB of memory.
// Also checks that it records correctly while several threads write and another one reads.
#include "perf.hpp"
#include "perf_report.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <latch>
#include <thread>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <gp_Ax2.hxx>

using namespace cad::perf;

namespace {

double median(std::vector<double> v) {
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// A plate with a row of holes: each step is one feature, as in a real model.
void rebuild_part(int features) {
    TopoDS_Shape part = BRepPrimAPI_MakeBox(10.0 * features, 20, 5).Shape();
    for (int i = 0; i < features; ++i) {
        const auto id = static_cast<std::uint32_t>(i + 1); // 0 means "no feature"
        Zone feature(Subsystem::Commands, id);
        TopoDS_Shape tool;
        {
            Zone zone(Subsystem::Geometry, id);
            tool = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(10.0 * i + 5, 10, -1), gp::DZ()), 3, 7).Shape();
        }
        Zone zone(Subsystem::Boolean, id);
        part = BRepAlgoAPI_Cut(part, tool).Shape();
    }
}

// The average without the highest and lowest fifth, and how far it can be off because of chance (two standard errors).
std::pair<double, double> average(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    const auto cut = static_cast<std::ptrdiff_t>(v.size() / 5);
    v = {v.begin() + cut, v.end() - cut};
    double sum = 0, squares = 0;
    for (const double x : v) sum += x;
    const double mean = sum / static_cast<double>(v.size());
    for (const double x : v) squares += (x - mean) * (x - mean);
    return {mean, 2 * std::sqrt(squares / static_cast<double>(v.size() - 1) / static_cast<double>(v.size()))};
}

double timed_ms(int features) {
    const std::uint64_t start = now_ns();
    rebuild_part(features);
    return static_cast<double>(now_ns() - start) / 1e6;
}

double zone_cost_ns() {
    std::vector<double> runs;
    for (int run = 0; run < 15; ++run) {
        constexpr int count = 200'000;
        const std::uint64_t start = now_ns();
        for (int i = 0; i < count; ++i) Zone zone(Subsystem::Interface, 1);
        runs.push_back(static_cast<double>(now_ns() - start) / count);
    }
    return median(runs);
}

bool threads_are_safe() {
    Recorder &recorder = Recorder::instance();
    recorder.clear();
    constexpr int writers = 8, per_thread = 200'000;
    std::atomic<bool> stop{false};
    std::atomic<int> corrupt{0}, snapshots{0};
    std::thread reader([&] {
        while (!stop) {
            for (const Event &e : recorder.snapshot())
                // Writers store duration = 2 * start + feature, so a mixed-up event is easy to detect.
                if (e.subsystem == Subsystem::Saving && e.duration_ns != 2 * e.start_ns + e.feature) ++corrupt;
            ++snapshots;
        }
    });
    // All writers must be alive at the same time; a thread that ends hands its buffer to the next one.
    std::latch started(writers), finished(writers);
    std::vector<std::thread> threads;
    for (int t = 0; t < writers; ++t)
        threads.emplace_back([&, t] {
            started.arrive_and_wait();
            for (int i = 1; i <= per_thread; ++i)
                recorder.record(Subsystem::Saving, static_cast<std::uint32_t>(t), Result::Done, static_cast<std::uint64_t>(i),
                                2 * static_cast<std::uint64_t>(i) + static_cast<std::uint64_t>(t));
            finished.arrive_and_wait();
        });
    for (auto &t : threads) t.join();
    stop = true;
    reader.join();
    const std::size_t kept = recorder.snapshot().size();
    std::printf("Threads: %d writers, %d snapshots taken meanwhile, %d corrupt events, %zu events kept\n", writers,
                snapshots.load(), corrupt.load(), kept);
    // Memory must not grow when many short threads come and go.
    for (int i = 0; i < 200; ++i) std::thread([] { Zone zone(Subsystem::Interface); }).join();
    recorder.clear();
    return corrupt == 0 && kept == writers * Recorder::kCapacity;
}

} // namespace

int main(int argc, char **argv) {
    Recorder &recorder = Recorder::instance();
    const double cost = zone_cost_ns();
    std::printf("One zone costs %.0f ns\n", cost);

    // Alternate with the recorder on and off, so that heat and other programs affect both equally.
    constexpr int features = 50;
    timed_ms(features);
    std::vector<double> on, off, ratio;
    for (int i = 0; i < 60; ++i) {
        const bool on_first = i % 2 == 0;
        recorder.set_enabled(on_first);
        const double first = timed_ms(features);
        recorder.set_enabled(!on_first);
        const double second = timed_ms(features);
        on.push_back(on_first ? first : second);
        off.push_back(on_first ? second : first);
        ratio.push_back(on.back() / off.back());
    }
    recorder.set_enabled(true);
    const auto [mean, chance] = average(ratio);
    const double measured = (mean - 1) * 100, noise = chance * 100;
    const double zones = features * 3;
    const double computed = zones * cost / (median(off) * 1e6) * 100;
    std::printf("50-feature rebuild: %.1f ms without, %.1f ms with recorder\n", median(off), median(on));
    std::printf("Overhead: %.2f%% measured, give or take %.2f%% by chance; %.4f%% calculated from the zone cost\n", measured, noise, computed);

    if (argc > 1) {
        recorder.clear();
        rebuild_part(features);
        const auto events = recorder.snapshot();
        std::ofstream(std::string(argv[1]) + ".trace.json", std::ios::binary) << to_trace_json(events);
        std::ofstream(std::string(argv[1]) + ".html", std::ios::binary) << to_html(events, "Plate with 50 holes: full rebuild");
    }

    const bool safe = threads_are_safe();
    const double megabytes = static_cast<double>(recorder.memory_bytes()) / 1048576.0;
    std::printf("Memory: %.2f MB in use, %.2f MB at most\n", megabytes,
                static_cast<double>(Recorder::kMaxThreads * Recorder::kCapacity * 24) / 1048576.0);

    // Too slow only if chance can't explain it. The calculated cost doesn't depend on what else the computer does.
    const bool ok = measured - noise < 1.0 && computed < 1.0 && safe && megabytes < 8;
    std::printf("\nS4 %s\n", ok ? "PASSED" : "FAILED");
    return ok ? 0 : 1;
}
