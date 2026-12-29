// SPDX-License-Identifier: LGPL-2.1-or-later
// Can several cuts be made in one boolean operation, and is the result the same as cutting one at a time?
// Speed counts for nothing if the shape or the stable names of its faces differ, so both are compared first.
#include "check_boolean.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace cad;
using naming::NamedShape;

namespace {

struct Hole {
    gp_Pnt start;
    gp_Dir direction;
    double radius, depth;
};

enum class Way { OneByOne, Together, TogetherParallel };

NamedShape block(double x, double y, double z) {
    NamedShape out{BRepPrimAPI_MakeBox(x, y, z).Shape(), {}};
    ShapeMap faces;
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) out.names[faces(i)] = "block/" + std::to_string(i);
    return out;
}

// The names include the hole's own number, so they don't depend on how the cutting is organised.
NamedShape tool_for(const Hole &hole, std::size_t number) {
    BRepPrimAPI_MakeCylinder cylinder(gp_Ax2(hole.start, hole.direction), hole.radius, hole.depth);
    const std::string prefix = "hole" + std::to_string(number) + "/";
    return {cylinder.Shape(), {{cylinder.Cylinder().LateralFace(), prefix + "side"},
                               {cylinder.Cylinder().TopFace(), prefix + "end"},
                               {cylinder.Cylinder().BottomFace(), prefix + "start"}}};
}

NamedShape cut(const NamedShape &from, const std::vector<NamedShape> &tools, bool parallel) {
    BRepAlgoAPI_Cut operation;
    ShapeList arguments, tool_shapes;
    arguments.Append(from.shape);
    std::vector<naming::Source> sources{{from, ""}};
    for (const NamedShape &tool : tools) tool_shapes.Append(tool.shape), sources.push_back({tool, ""});
    operation.SetArguments(arguments);
    operation.SetTools(tool_shapes);
    operation.SetRunParallel(parallel);
    operation.Build();
    if (!operation.IsDone() || operation.HasErrors()) return {};
    return {operation.Shape(), naming::carry_names(operation, sources)};
}

NamedShape drill(NamedShape part, const std::vector<Hole> &holes, Way way) {
    std::vector<NamedShape> tools;
    for (std::size_t i = 0; i < holes.size(); ++i) {
        tools.push_back(tool_for(holes[i], i + 1));
        if (way == Way::OneByOne) part = cut(part, tools, false), tools.clear();
    }
    return way == Way::OneByOne ? part : cut(part, tools, way == Way::TogetherParallel);
}

struct FaceInfo {
    std::string name;
    double area;
    gp_Pnt centre;
};

std::vector<FaceInfo> describe(const NamedShape &part) {
    std::vector<FaceInfo> out;
    ShapeMap faces;
    TopExp::MapShapes(part.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        GProp_GProps p;
        BRepGProp::SurfaceProperties(faces(i), p, 1e-7);
        const auto name = part.names.find(faces(i));
        out.push_back({name == part.names.end() ? "?" : name->second, p.Mass(), p.CentreOfMass()});
    }
    return out;
}

// Returns an empty text if both parts are the same.
std::string compare(const NamedShape &a, const NamedShape &b) {
    if (a.shape.IsNull() || b.shape.IsNull()) return "cut failed";
    if (!BRepCheck_Analyzer(b.shape).IsValid()) return "invalid shape";
    const auto number = [](double v) {
        char s[32];
        std::snprintf(s, sizeof s, "%.1e", v);
        return std::string(s);
    };
    if (const double d = std::abs(accurate_volume(a.shape) - accurate_volume(b.shape)); d > 1e-6 * accurate_volume(a.shape)) return "different volume by " + number(d) + " mm3";
    const auto fa = describe(a), fb = describe(b);
    if (fa.size() != fb.size()) return "faces: " + std::to_string(fa.size()) + " and " + std::to_string(fb.size());
    // Pieces of one face can have equal areas, so each is matched with the nearest piece of the same name.
    std::vector<bool> used(fb.size());
    for (const FaceInfo &face : fa) {
        if (face.name == "?") return "face without a name";
        std::size_t best = fb.size();
        for (std::size_t i = 0; i < fb.size(); ++i)
            if (!used[i] && fb[i].name == face.name && (best == fb.size() || fb[i].centre.Distance(face.centre) < fb[best].centre.Distance(face.centre))) best = i;
        if (best == fb.size()) return "names: " + face.name + " is missing";
        used[best] = true;
        const double area = std::abs(face.area - fb[best].area), centre = face.centre.Distance(fb[best].centre);
        if (area > 1e-5 + 1e-6 * face.area || centre > 1e-4)
            return "face " + face.name + ": area differs by " + number(area) + " mm2 of " + number(face.area) + ", centre by " + number(centre) + " mm";
    }
    return {};
}

std::vector<Hole> grid(int count) {
    std::vector<Hole> out;
    const int across = static_cast<int>(std::ceil(std::sqrt(count)));
    for (int i = 0; i < count; ++i) out.push_back({{10.0 * (i % across) + 5, 10.0 * (i / across) + 5, 6}, -gp::DZ(), 3, 7});
    return out;
}

int failures = 0;

void same_result() {
    const gp_Dir down = -gp::DZ(), right = gp::DX();
    const auto at = [&](double x, double y, double r, double depth) { return Hole{{x, y, 21}, down, r, depth}; };
    const struct {
        const char *what;
        std::vector<Hole> holes;
    } cases[] = {
        {"separate through holes", {at(20, 20, 5, 22), at(50, 20, 5, 22), at(80, 40, 8, 22)}},
        {"blind holes of different depth", {at(20, 20, 5, 6), at(50, 20, 5, 11), at(80, 40, 8, 16)}},
        {"two overlapping holes", {at(40, 30, 8, 22), at(50, 30, 8, 22)}},
        {"three holes overlapping each other", {at(40, 30, 8, 22), at(50, 30, 8, 22), at(45, 38, 8, 22)}},
        {"overlapping, different depths", {at(40, 30, 8, 22), at(50, 30, 8, 11)}},
        {"counterbore", {at(40, 30, 4, 22), at(40, 30, 8, 6)}},
        {"counterbore, large hole first", {at(40, 30, 8, 6), at(40, 30, 4, 22)}},
        {"crossing holes", {at(40, 30, 5, 22), Hole{{-1, 30, 10}, right, 4, 102}}},
        {"crossing holes of equal size", {at(40, 30, 5, 22), Hole{{-1, 30, 10}, right, 5, 102}}},
        {"hole through an edge", {at(0, 30, 6, 22), at(100, 60, 6, 22)}},
        {"holes that touch in one line", {at(40, 30, 5, 22), at(50, 30, 5, 22)}},
        {"hole touching a side", {at(5, 30, 5, 22), at(50, 30, 5, 22)}},
        {"same hole twice", {at(40, 30, 5, 22), at(40, 30, 5, 22)}},
        {"small hole inside a large one", {at(40, 30, 9, 22), at(42, 30, 3, 22)}},
        {"hole that misses the part", {at(40, 30, 5, 22), at(300, 30, 5, 22)}},
        {"holes that cut the part in two", {at(50, 0, 21, 22), at(50, 40, 21, 22), at(50, 62, 8, 22)}},
    };
    std::puts("Is the result the same as cutting one at a time?");
    for (const auto &c : cases) {
        const NamedShape base = block(100, 60, 20);
        const NamedShape reference = drill(base, c.holes, Way::OneByOne);
        const std::string serial = compare(reference, drill(base, c.holes, Way::Together));
        const std::string parallel = compare(reference, drill(base, c.holes, Way::TogetherParallel));
        const bool ok = serial.empty() && parallel.empty();
        std::printf("  %-38s %s %s\n", c.what, ok ? "same" : "DIFFERENT:", ok ? "" : (serial.empty() ? parallel : serial).c_str());
        failures += !ok;
    }
}

double from(std::mt19937 &random, double lo, double hi) { return lo + (hi - lo) * (random() / 4294967295.0); }

// Compares the shape with the definition: solid means inside the block and outside every hole. Returns the number of
// points on the wrong side. Points close to a surface are skipped.
int wrong_points(const TopoDS_Shape &shape, const std::vector<Hole> &holes, std::mt19937 &random, int count) {
    int wrong = 0;
    ShapeMap solids;
    TopExp::MapShapes(shape, TopAbs_SOLID, solids);
    std::deque<BRepClass3d_SolidClassifier> classifiers; // they cannot be moved
    for (int i = 1; i <= solids.Extent(); ++i) classifiers.emplace_back(solids(i));
    for (int n = 0; n < count; ++n) {
        const gp_Pnt p(from(random, -2, 102), from(random, -2, 62), from(random, -2, 22));
        double depth = std::min({p.X(), 100 - p.X(), p.Y(), 60 - p.Y(), p.Z(), 20 - p.Z()}); // how far inside the material
        for (const Hole &h : holes) {
            const gp_Vec to(h.start, p);
            const double along = to.Dot(gp_Vec(h.direction)), across = to.Crossed(gp_Vec(h.direction)).Magnitude();
            depth = std::min(depth, std::max({across - h.radius, -along, along - h.depth}));
        }
        if (std::abs(depth) < 0.01) continue;
        bool inside = false;
        for (auto &c : classifiers) {
            c.Perform(p, 1e-7);
            inside |= c.State() == TopAbs_IN;
        }
        wrong += inside != (depth > 0);
    }
    return wrong;
}

void random_patterns(int patterns, int first) {
    // Positions and sizes are rounded to whole and half millimetres, so that touching and coinciding holes happen often.
    std::atomic<int> next{0}, different{0}, together_wrong{0}, single_wrong{0}, missed{0}, false_alarms{0}, faults{0}, faults_missed{0};
    std::mutex print;
    std::vector<std::thread> workers;
    for (int w = 0; w < 12; ++w)
        workers.emplace_back([&] {
            for (int seed; (seed = first + next++) < first + patterns;) {
                std::mt19937 random(static_cast<unsigned>(seed));
                std::vector<Hole> holes;
                const int count = 2 + static_cast<int>(random() % 7);
                for (int i = 0; i < count; ++i) {
                    const double r = std::round(from(random, 2, 20)) / 2, x = std::round(from(random, 0, 100)), y = std::round(from(random, 0, 60));
                    const unsigned kind = random() % 10;
                    if (kind < 7) holes.push_back({{x, y, 21}, -gp::DZ(), r, random() % 2 ? 22.0 : std::round(from(random, 2, 19))});
                    else if (kind < 9) holes.push_back({{-1, y, 10}, gp::DX(), r, std::round(from(random, 5, 102))});
                    else holes.push_back({{x, y, 24}, gp_Dir(0.5, 0.25, -1), r, 40});
                }
                const NamedShape base = block(100, 60, 20);
                const NamedShape one = drill(base, holes, Way::OneByOne), all = drill(base, holes, Way::Together);
                const std::string difference = compare(one, all);
                const int bad_all = all.shape.IsNull() ? 999 : wrong_points(all.shape, holes, random, 300);
                const int bad_one = one.shape.IsNull() ? 999 : wrong_points(one.shape, holes, random, 300);
                // Does our own check find the wrong shapes, and only those?
                std::vector<TopoDS_Shape> tools;
                for (std::size_t i = 0; i < holes.size(); ++i) tools.push_back(tool_for(holes[i], i + 1).shape);
                const bool alarm_all = !all.shape.IsNull() && !check_cut(base.shape, tools, all.shape).empty();
                const bool alarm_one = !one.shape.IsNull() && !check_cut(base.shape, tools, one.shape).empty();
                missed += (bad_all > 0 && !alarm_all) + (bad_one > 0 && !alarm_one);
                false_alarms += (bad_all == 0 && alarm_all) + (bad_one == 0 && alarm_one);
                // A deliberate fault: leave one hole out. The check must name exactly that hole if material was left over.
                std::vector<Hole> fewer = holes;
                const std::size_t skipped = random() % holes.size();
                fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(skipped));
                const TopoDS_Shape faulty = drill(base, fewer, Way::Together).shape;
                const double left = all.shape.IsNull() || faulty.IsNull() ? 0 : accurate_volume(faulty) - accurate_volume(all.shape);
                if (left > 1) { // mm3
                    ++faults;
                    const auto found = check_cut(base.shape, tools, faulty);
                    if (std::find(found.begin(), found.end(), static_cast<int>(skipped)) == found.end()) {
                        ++faults_missed;
                        const std::lock_guard lock(print);
                        std::printf("  pattern %d: check missed hole %zu of %zu, %.1f mm3 left over; it named", seed, skipped + 1, holes.size(), left);
                        for (const int f : found) std::printf(" %d", f + 1);
                        std::printf("; points on the wrong side without that hole: %d\n", wrong_points(faulty, fewer, random, 3000));
                        for (const Hole &h : holes)
                            std::printf("      hole at (%g, %g, %g), direction (%.2f, %.2f, %.2f), radius %g, depth %g\n", h.start.X(), h.start.Y(),
                                        h.start.Z(), h.direction.X(), h.direction.Y(), h.direction.Z(), h.radius, h.depth);
                    }
                }
                different += !difference.empty(), together_wrong += bad_all > 0, single_wrong += bad_one > 0;
                if (!difference.empty() || bad_all || bad_one || alarm_all || alarm_one) {
                    const std::lock_guard lock(print);
                    std::printf("  pattern %d, %d holes: %s; points on the wrong side: %d together, %d one by one; valid: %d, %d; our check: %s, %s\n", seed, count,
                                difference.empty() ? "same" : difference.c_str(), bad_all, bad_one, int{BRepCheck_Analyzer(all.shape).IsValid()},
                                int{BRepCheck_Analyzer(one.shape).IsValid()}, alarm_all ? "wrong" : "fine", alarm_one ? "wrong" : "fine");
                }
            }
        });
    for (auto &w : workers) w.join();
    std::printf("%d random patterns: %d differ; wrong shape: %d together, %d one by one\n", patterns, different.load(), together_wrong.load(), single_wrong.load());
    std::printf("Our own check: %d wrong shapes missed, %d false alarms\n", missed.load(), false_alarms.load());
    std::printf("Deliberately skipped holes: %d, not noticed: %d\n", faults.load(), faults_missed.load());
    failures += together_wrong != 0;
}

double median_ms(int runs, const NamedShape &base, const std::vector<Hole> &holes, Way way, NamedShape &result) {
    std::vector<double> ms;
    for (int i = 0; i < runs; ++i) {
        const std::uint64_t start = perf::now_ns();
        result = drill(base, holes, way);
        ms.push_back(static_cast<double>(perf::now_ns() - start) / 1e6);
    }
    std::nth_element(ms.begin(), ms.begin() + runs / 2, ms.end());
    return ms[static_cast<std::size_t>(runs / 2)];
}

void speed() {
    std::printf("\n%8s %14s %14s %22s %10s %11s\n", "Holes", "one by one", "together", "together, threads", "of it names", "our check");
    for (const int count : {1, 2, 10, 50, 200, 800}) {
        const auto holes = grid(count);
        const double side = 10 * std::ceil(std::sqrt(count));
        const NamedShape base = block(side, side, 5);
        NamedShape one_by_one, at_once, with_threads;
        const double single = count > 200 ? -1 : median_ms(count > 50 ? 1 : 9, base, holes, Way::OneByOne, one_by_one);
        const double together = median_ms(count > 200 ? 3 : 9, base, holes, Way::Together, at_once);
        const double threads = median_ms(count > 200 ? 3 : 9, base, holes, Way::TogetherParallel, with_threads);
        perf::Recorder::instance().clear();
        drill(base, holes, Way::TogetherParallel);
        double naming_ms = 0;
        for (const perf::Event &e : perf::Recorder::instance().snapshot())
            if (e.subsystem == perf::Subsystem::Naming) naming_ms += static_cast<double>(e.duration_ns) / 1e6;
        std::vector<TopoDS_Shape> tools;
        for (std::size_t i = 0; i < holes.size(); ++i) tools.push_back(tool_for(holes[i], i + 1).shape);
        const std::uint64_t check_start = perf::now_ns();
        failures += !check_cut(base.shape, tools, with_threads.shape).empty();
        const double check_ms = static_cast<double>(perf::now_ns() - check_start) / 1e6;
        std::printf("%8d ", count);
        if (single >= 0) std::printf("%11.1f ms ", single);
        else std::printf("%14s ", "not measured");
        std::printf("%11.1f ms %19.1f ms %7.1f ms %8.1f ms", together, threads, naming_ms, check_ms);
        if (single >= 0) std::printf("   %.1f times faster", single / std::min(together, threads));
        std::puts("");
        const std::string problem = compare(single >= 0 ? one_by_one : at_once, with_threads);
        if (!problem.empty()) std::printf("  DIFFERENT: %s\n", problem.c_str()), ++failures;
    }
}

} // namespace

int main(int argc, char **argv) {
    // hole_speed same [patterns] [first pattern] | speed
    std::setvbuf(stdout, nullptr, _IOLBF, 1024);
    const std::string part = argc > 1 ? argv[1] : "same";
    const std::uint64_t start = perf::now_ns();
    if (part == "speed") speed();
    else same_result(), random_patterns(argc > 2 ? std::atoi(argv[2]) : 400, argc > 3 ? std::atoi(argv[3]) : 0);
    std::printf("\n%s in %.0f s\n", failures ? "FAILED" : "PASSED", static_cast<double>(perf::now_ns() - start) / 1e9);
    return failures ? 1 : 0;
}
