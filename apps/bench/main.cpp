// SPDX-License-Identifier: LGPL-2.1-or-later
// Measures typical work (feature PF-03). scripts/bench.py runs it for two builds in turn and compares them.
//   vulcano-bench list          names of all benchmarks
//   vulcano-bench run <name>    runs one and prints a line of JSON
// Every benchmark gets a process of its own, so that its peak memory can be told apart.
#include "error.hpp"
#include "files.hpp"
#include "perf.hpp"
#include "process.hpp"
#include "query.hpp"
#include "scene.hpp"
#include "session.hpp"
#include "step.hpp"
#include "stl.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>

#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

using namespace cad;

namespace {

// Instructions of this process, without the kernel. Varies much less than time, but many virtual machines can't count them.
class Instructions {
public:
#ifdef __linux__
    Instructions() {
        perf_event_attr a{};
        a.type = PERF_TYPE_HARDWARE, a.size = sizeof a, a.config = PERF_COUNT_HW_INSTRUCTIONS;
        a.disabled = 1, a.exclude_kernel = 1, a.exclude_hv = 1, a.inherit = 1;
        file_ = static_cast<int>(syscall(SYS_perf_event_open, &a, 0, -1, -1, 0));
    }
    ~Instructions() {
        if (file_ >= 0) close(file_);
    }
    void start() {
        if (file_ >= 0) ioctl(file_, PERF_EVENT_IOC_RESET, 0), ioctl(file_, PERF_EVENT_IOC_ENABLE, 0);
    }
    std::uint64_t stop() {
        std::uint64_t n = 0;
        if (file_ < 0) return 0;
        ioctl(file_, PERF_EVENT_IOC_DISABLE, 0);
        return read(file_, &n, sizeof n) == sizeof n ? n : 0;
    }

private:
    int file_ = -1;
#else
    void start() {}
    std::uint64_t stop() { return 0; }
#endif
};

void must(Session &s, const Json &commands) {
    const Outcome o = commands.is_array() ? s.run_all(commands) : s.run(commands);
    if (!o.ok) throw Error(o.message);
}

const Json kPlate = Json::parse(R"({"cmd":"box","name":"plate","size":[400,300,20]})");

Json at(double x, double y) { return {x, y, 20}; }

// A plate with holes, bosses, pockets and fillets in turn: "count" features in all.
Json part(int count) {
    Json out = Json::array({kPlate});
    for (int i = 0; i + 1 < count; ++i) {
        const double x = 15 + 20 * (i % 19), y = 15 + 25 * (i / 19);
        const std::string n = std::to_string(i);
        if (i % 5 == 3) out.push_back({{"cmd", "cylinder"}, {"name", "boss" + n}, {"diameter", 12}, {"height", 30}, {"centre", {x, y, 0}}});
        else if (i % 5 == 4) out.push_back({{"cmd", "fillet"}, {"name", "f" + n}, {"radius", 1}, {"edges", {{{"between", {"plate/top", "boss" + std::to_string(i - 1) + "/side"}}}}}});
        else if (i % 5 == 1) out.push_back({{"cmd", "box"}, {"name", "pocket" + n}, {"size", {10, 14, 8}}, {"corner", {x - 5, y - 7, 12}}, {"operation", "cut"}});
        else out.push_back({{"cmd", "hole"}, {"name", "h" + n}, {"diameter", 8}, {"at", at(x, y)}});
    }
    return out;
}

// A staircase of lines, each with a direction and most with a length.
Json stairs(int constraints) {
    Json shapes = Json::array(), rules = Json::array();
    double x = 0, y = 0;
    for (int i = 0; 2 * i < constraints; ++i) {
        const double nx = x + (i % 2 ? 0 : 10), ny = y + (i % 2 ? 10 : 0);
        const std::string name = "l" + std::to_string(i);
        shapes.push_back({{"shape", "line"}, {"name", name}, {"from", {x, y}}, {"to", {nx, ny}}});
        rules.push_back({{"constraint", i % 2 ? "vertical" : "horizontal"}, {"of", name}});
        rules.push_back({{"constraint", "distance"}, {"of", name}, {"value", 10 + 0.01 * i}});
        x = nx, y = ny;
    }
    return {{"cmd", "sketch"}, {"shapes", shapes}, {"constraints", rules}};
}

struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("vulcano-bench-" + std::to_string(perf::now_ns()));
    Folder() { std::filesystem::create_directory(path); }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

using Work = std::function<void()>;
struct Benchmark {
    const char *name, *help;
    std::function<Work(const Folder &)> prepare; // returns what is measured
};

// Commands on a part that is already there. Undoing them is not measured, because every run works on a copy.
Work on(const Json &start, const Json &commands) {
    Session s;
    must(s, start);
    return [document = s.document(), commands] {
        Session copy{Document(document)};
        must(copy, commands);
    };
}
Work whole(const Json &commands) {
    return [commands] {
        Session s;
        must(s, commands);
    };
}

const std::vector<Benchmark> &all() {
    static const Json rounded{{"cmd", "fillet"}, {"radius", 1}, {"edges", {{{"face", "plate/top"}}}}};
    static const auto holes = [](int n) {
        Json places = Json::array();
        for (int i = 0; i < n; ++i) places.push_back(at(15 + 20 * (i % 19), 15 + 25 * (i / 19)));
        return Json{{"cmd", "hole"}, {"diameter", 8}, {"at", places}};
    };
    static const std::vector<Benchmark> list{
        {"join_box", "Join a box", [](const Folder &) { return on(kPlate, {{"cmd", "box"}, {"size", {30, 30, 60}}}); }},
        {"hole_1", "Drill a hole", [](const Folder &) { return on(kPlate, holes(1)); }},
        {"holes_200", "Drill 200 holes at once", [](const Folder &) { return on(kPlate, holes(200)); }},
        {"cut_torus", "Cut a ring out of a sphere", [](const Folder &) { return on({{"cmd", "sphere"}, {"diameter", 50}}, {{"cmd", "torus"}, {"diameter", 45}, {"thickness", 12}, {"operation", "cut"}}); }},
        {"fillet_1", "Round one edge", [](const Folder &) { return on(kPlate, {{"cmd", "fillet"}, {"radius", 3}, {"edges", {{{"between", {"plate/top", "plate/left"}}}}}}); }},
        {"fillet_50", "Round the edges of a face with 50 holes", [](const Folder &) { return on(Json::array({kPlate, holes(50)}), rounded); }},
        {"part_10", "Build a part with 10 features", [](const Folder &) { return whole(part(10)); }},
        {"part_50", "Build a part with 50 features", [](const Folder &) { return whole(part(50)); }},
        {"part_200", "Build a part with 200 features", [](const Folder &) { return whole(part(200)); }},
        {"edit_50", "Edit a feature in the middle of 50", [](const Folder &) { return on(part(50), {{"cmd", "edit"}, {"feature", "h25"}, {"set", {{"diameter", 7}}}}); }},
        {"pick_edges", "Find an edge by its faces on a part with 200 features", [](const Folder &) {
             Session s;
             must(s, part(200));
             return Work([document = s.document()] {
                 for (int i = 0; i < 20; ++i) pick_edges(document, document.features.size(), Json::parse(R"([{"between":["plate/top","plate/left"]}])"), "");
             });
         }},
        {"sketch_20", "Solve a sketch with 20 constraints", [](const Folder &) { return whole(stairs(20)); }},
        {"sketch_100", "Solve a sketch with 100 constraints", [](const Folder &) { return whole(stairs(100)); }},
        {"sketch_500", "Solve a sketch with 500 constraints", [](const Folder &) { return whole(stairs(500)); }},
        {"save_50", "Save a part with 50 features", [](const Folder &f) {
             Session s;
             must(s, part(50));
             return Work([document = s.document(), file = f.path / "a.vpart"] { save(document, file); });
         }},
        {"open_50", "Open a part with 50 features", [](const Folder &f) {
             Session s;
             must(s, part(50));
             save(s.document(), f.path / "a.vpart");
             return Work([file = f.path / "a.vpart"] { load(file); });
         }},
        {"step_export", "Export a part with 50 features as STEP, and read it back", [](const Folder &f) {
             Session s;
             must(s, part(50));
             return Work([body = s.document().body(), file = f.path / "a.step"] { io::export_step(body, file, {"A-1", "Plate", "", ""}); });
         }},
        {"step_import", "Import that STEP file", [](const Folder &f) {
             Session s;
             must(s, part(50));
             io::export_step(s.document().body(), f.path / "a.step", {"A-1", "Plate", "", ""});
             return whole({{"cmd", "import"}, {"file", to_utf8(f.path / "a.step")}});
         }},
        {"stl_export", "Make triangles of a part with 50 features", [](const Folder &f) {
             Session s;
             must(s, part(50));
             return Work([body = s.document().body(), file = f.path / "a.stl"] { io::export_stl(body, file, {}); });
         }},
        {"picture", "Draw a part with 50 features, with labels", [](const Folder &) {
             Session s;
             must(s, part(50));
             return Work([document = s.document()] {
                 render::Options options;
                 options.labels = true;
                 render::png(render::draw(scene(document, options.width), options).picture);
             });
         }},
        {"find_edges", "Search a part with 50 features for edges", [](const Folder &) {
             Session s;
             must(s, part(50));
             return Work([document = s.document()] { find_geometry(document, {{"what", "edges"}, {"corner", "inside"}}); });
         }},
    };
    return list;
}

int run(const std::string &name) {
    const auto it = std::find_if(all().begin(), all().end(), [&](const Benchmark &b) { return b.name == name; });
    if (it == all().end()) throw Error("There is no benchmark called \"" + name + "\". Use \"vulcano-bench list\".");
    const Folder folder;
    const Work work = it->prepare(folder);
    work(); // the first run fills caches
    std::vector<double> times;
    std::vector<std::uint64_t> counts;
    Instructions counter;
    double total = 0;
    while (times.size() < 3 || (total < 300 && times.size() < 50)) {
        counter.start();
        const std::uint64_t start = perf::now_ns();
        work();
        times.push_back(static_cast<double>(perf::now_ns() - start) / 1e6);
        counts.push_back(counter.stop());
        total += times.back();
    }
    const auto middle = [](auto v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    Json out{{"name", it->name}, {"help", it->help}, {"ms", middle(times)}, {"runs", times.size()}, {"peak_mb", static_cast<double>(peak_memory()) / 1e6}};
    if (middle(counts) > 0) out["instructions"] = middle(counts);
    std::printf("%s\n", out.dump().c_str());
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        const std::string what = argc > 1 ? argv[1] : "";
        if (what == "run" && argc == 3) return run(argv[2]);
        if (what != "list" || argc != 2) {
            std::fputs("Usage: vulcano-bench list | vulcano-bench run <name>\n", stderr);
            return 2;
        }
        for (const Benchmark &b : all()) std::printf("%s\n", b.name);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
