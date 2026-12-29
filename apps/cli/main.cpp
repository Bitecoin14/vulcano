// SPDX-License-Identifier: LGPL-2.1-or-later
// The command line (feature AI-02). Everything works without a window.
#include "error.hpp"
#include "inspect.hpp"
#include "linked.hpp"
#include "perf_report.hpp"
#include "session.hpp"
#include "step.hpp"
#include "stl.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

#ifdef _WIN32
#include <windows.h>

#include <shellapi.h>
#endif

using namespace cad;

namespace {

const char *const kHelp = R"(Usage:
  vulcano run <script.json> [options]     Run a list of commands and check the model
  vulcano check <part> [options]          Open a part, STEP or STL file and check it
  vulcano convert <from> <to> [options]   Turn a part, STEP or STL file into a part, STEP or STL file
  vulcano measure <part> <face> [<face>]  Measure a face, or the distance and angle between two. An edge is written as
                                          "face & face": the two faces that meet there
  vulcano profile <script.json or part> <report.html>
                                          Calculate everything and show where the time goes. Also writes
                                          <report>.trace.json for https://ui.perfetto.dev
  vulcano recover <journal> [options]     Restore the work from a recovery file
  vulcano commands                        Describe all commands as JSON Schema

Options:
  --save <part.vpart>     Save the part
  --step <file.step>      Export as STEP and compare the file with the model
  --stl <file.stl>        Export as STL, check the triangles and read the file back
  --tolerance <mm>        Largest distance between the STL file and the real surface. Default: 0.05
  --json                  Print the result as JSON
)";

struct Options {
    std::vector<std::string> plain;
    std::string save, step, stl;
    double tolerance = 0.05;
    bool json = false;
};

Options parse(const std::vector<std::string> &args) {
    Options o;
    for (std::size_t i = 2; i < args.size(); ++i) {
        const std::string &a = args[i];
        if (a == "--json") o.json = true;
        else if (a == "--save" || a == "--step" || a == "--stl" || a == "--tolerance") {
            if (++i >= args.size()) throw Error(a + (a == "--tolerance" ? " needs a length." : " needs a file name."));
            if (a == "--tolerance") o.tolerance = to_length(evaluate(args[i], {}), "tolerance");
            else (a == "--save" ? o.save : a == "--step" ? o.step : o.stl) = args[i];
        } else if (a.starts_with("--")) throw Error("Unknown option " + a + ".\n\n" + kHelp);
        else o.plain.push_back(a);
    }
    return o;
}

Session run_script(const std::string &file, std::vector<std::string> &notes) {
    const Json json = Json::parse(read_file(from_utf8(file)), nullptr, false, true); // comments are allowed
    if (json.is_discarded()) throw Error("\"" + file + "\" is not valid JSON.");
    Session session;
    const Outcome outcome = session.run_all(json.is_object() && json.contains("commands") ? json["commands"] : json);
    if (!outcome.ok) throw Error(outcome.message);
    notes.insert(notes.end(), outcome.warnings.begin(), outcome.warnings.end());
    return session;
}

Json point(const Vec3 &v) { return {v.x, v.y, v.z}; }

std::string ending(const std::string &file) {
    std::string e = to_utf8(from_utf8(file).extension());
    for (char &c : e) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return e;
}

Session open(const std::string &file, std::vector<std::string> &notes) {
    const std::string e = ending(file);
    if (e != ".step" && e != ".stp" && e != ".stl") return Session(load(from_utf8(file)));
    Session session;
    const Outcome outcome = session.run({{"cmd", "import"}, {"file", file}});
    if (!outcome.ok) throw Error(outcome.message);
    notes.insert(notes.end(), outcome.warnings.begin(), outcome.warnings.end());
    return session;
}

std::string short_text(double v) {
    const double rounded = std::round(v * 1e6) / 1e6;
    return format(rounded == 0 ? 0 : rounded);
}
std::string text(const Vec3 &v) { return "(" + short_text(v.x) + ", " + short_text(v.y) + ", " + short_text(v.z) + ")"; }
double degrees(double radians) { return radians * 180 / 3.14159265358979323846; }

int measure(const geometry::Shape &body, const Options &options) {
    Json out = Json::object(), items = Json::array();
    std::string lines;
    const auto line = [&](const std::string &what, const std::string &value) { lines += what + std::string(10 - std::min<std::size_t>(what.size(), 9), ' ') + value + "\n"; };
    for (std::size_t i = 1; i < options.plain.size(); ++i) {
        const geometry::Item item = geometry::inspect(body, options.plain[i]);
        Json j{{"what", options.plain[i]}, {"kind", item.kind}, {"pieces", item.pieces}};
        line(options.plain[i] + ":", item.kind + (item.pieces > 1 ? " in " + std::to_string(item.pieces) + " pieces" : ""));
        if (item.area > 0) j["area_mm2"] = item.area, line("  Area", short_text(item.area) + " mm2");
        if (item.length > 0) j["length_mm"] = item.length, line("  Length", short_text(item.length) + " mm");
        if (item.radius) j["radius_mm"] = *item.radius, line("  Radius", short_text(*item.radius) + " mm (diameter " + short_text(2 * *item.radius) + " mm)");
        if (item.direction) j["direction"] = point(*item.direction), line(item.kind == "flat face" ? "  Normal" : "  Axis", text(*item.direction));
        if (item.position) j["position_mm"] = point(*item.position);
        items.push_back(j);
    }
    out["items"] = items;
    if (options.plain.size() == 3) {
        const geometry::Between b = geometry::inspect(body, options.plain[1], options.plain[2]);
        out["distance_mm"] = b.distance, out["from_mm"] = point(b.from), out["to_mm"] = point(b.to);
        lines += "Between them:\n";
        line("  Shortest", short_text(b.distance) + " mm, from " + text(b.from) + " to " + text(b.to));
        if (b.angle) out["angle_deg"] = degrees(*b.angle), line("  Angle", short_text(degrees(*b.angle)) + " deg");
        if (b.spacing) out["spacing_mm"] = *b.spacing, line("  Spacing", short_text(*b.spacing) + " mm between the parallel planes, axes or lines");
    }
    std::fputs((options.json ? out.dump(2) + "\n" : lines).c_str(), stdout);
    return 0;
}

// Prints the model's measures and problems, writes the requested files, and returns the exit code.
int finish(const Session &session, const Options &options, std::vector<std::string> notes) {
    const Document &document = session.document();
    bool good = true;
    Json problems = Json::array();
    for (const Feature &f : document.features)
        if (!f.problem.empty()) problems.push_back(f.name + ": " + f.problem), good = false;
    Json meshes = Json::array();
    for (const Feature &f : document.features) {
        if (!f.imported || !f.imported->mesh) continue;
        const geometry::MeshMeasures m = geometry::measure(*f.imported->mesh);
        meshes.push_back({{"name", f.name}, {"triangles", f.imported->mesh->triangles.size()}, {"closed", m.open == 0}, {"pieces", m.pieces}, {"volume_mm3", m.volume}, {"area_mm2", m.area}, {"low_mm", point(m.low)}, {"high_mm", point(m.high)}});
        if (!options.json)
            std::printf("Mesh    %s: %zu triangles, %s, %.3f x %.3f x %.3f mm, volume %.3f mm3\n", f.name.c_str(), f.imported->mesh->triangles.size(), m.open ? "NOT closed" : "closed", m.high.x - m.low.x, m.high.y - m.low.y, m.high.z - m.low.z, m.volume);
    }
    std::vector<Body> bodies = document.bodies();
    const bool several = bodies.size() > 1;
    if (bodies.empty() && meshes.empty()) bodies.emplace_back(); // the check says that there is nothing. A part can consist of a mesh only
    Json body_list = Json::array();
    for (const Body &b : bodies) {
        for (const geometry::Issue &issue : geometry::check(b.shape)) {
            const std::string line = (several ? b.name + ": " : "") + issue.text;
            if (!issue.error) notes.push_back(line);
            else problems.push_back(line), good = false;
        }
        if (!b.shape) continue;
        const geometry::Measures m = geometry::measure(b.shape);
        body_list.push_back({{"name", b.name}, {"volume_mm3", m.volume}, {"faces", m.faces}, {"solids", m.solids}, {"low_mm", point(m.low)}, {"high_mm", point(m.high)}});
        if (several && !options.json) std::printf("Body    %s: volume %.3f mm3, %d faces\n", b.name.c_str(), m.volume, m.faces);
    }
    Json sketches = Json::array();
    for (const Feature &f : document.features) {
        if (!f.sketch) continue;
        const sketch::Solution &s = f.sketch->solution;
        const bool closed = f.sketch->open.empty();
        Json shapes = Json::object();
        for (const sketch::Shape &shape : s.shapes) shapes[shape.name] = shape.at;
        sketches.push_back({{"name", f.name}, {"freedom", s.freedom}, {"loose", s.loose}, {"closed", closed}, {"outlines", f.sketch->profile.regions.size()}, {"area_mm2", sketch::measure(f.sketch->profile).area}, {"shapes", shapes}});
        if (!closed) sketches.back()["open"] = f.sketch->open;
        if (options.json) continue;
        const std::string state = s.freedom == 0 ? "fully defined" : std::to_string(s.freedom) + (s.freedom == 1 ? " value" : " values") + " can still change (" + listed(s.loose, 5) + ")";
        std::printf("Sketch  %s: %s. %s\n", f.name.c_str(), state.c_str(), closed ? ("Area " + format(std::round(sketches.back()["area_mm2"].get<double>() * 1000) / 1000) + " mm2.").c_str() : f.sketch->open.c_str());
    }
    Json out{{"ok", good}, {"problems", problems}, {"notes", notes}, {"features", document.feature_names()}};
    if (!sketches.empty()) out["sketches"] = sketches;
    if (!meshes.empty()) out["meshes"] = meshes;
    out["bodies"] = body_list;
    if (document.body()) {
        const geometry::Measures m = geometry::measure(document.body());
        out["measures"] = {{"volume_mm3", m.volume}, {"area_mm2", m.area}, {"centre_mm", point(m.centre)}, {"low_mm", point(m.low)}, {"high_mm", point(m.high)}, {"solids", m.solids}, {"faces", m.faces}, {"edges", m.edges}};
        if (const auto density = document.part.find("density"); density != document.part.end())
            out["measures"]["mass_kg"] = m.volume * 1e-9 * to_number(evaluate(density->second, lookup_in(parameter_values(document))), "density");
        if (!options.json) {
            std::printf("Size    %.3f x %.3f x %.3f mm\nVolume  %.3f mm3\nArea    %.3f mm2\n", m.high.x - m.low.x, m.high.y - m.low.y, m.high.z - m.low.z, m.volume, m.area);
            if (out["measures"].contains("mass_kg")) std::printf("Mass    %.4f kg\n", out["measures"]["mass_kg"].get<double>());
            std::printf("Faces   %d\n", m.faces);
        }
    }
    if (!options.save.empty()) save(document, from_utf8(options.save));
    if (!options.stl.empty()) {
        if (!good) throw Error("The model has problems, so it was not exported: " + problems[0].get<std::string>());
        const auto report = io::export_stl(document.body(), from_utf8(options.stl), {options.tolerance});
        out["stl"] = {{"file", options.stl}, {"bytes", report.bytes}, {"triangles", report.triangles}, {"deviation_mm", report.deviation}};
        if (!options.json) std::printf("STL     %s, %zu triangles, at most %.4f mm from the real surface\n", options.stl.c_str(), report.triangles, report.deviation);
    }
    if (!options.step.empty()) {
        if (!good) throw Error("The model has problems, so it was not exported: " + problems[0].get<std::string>());
        const auto part = [&](const char *name) {
            const auto it = document.part.find(name);
            return it == document.part.end() ? std::string() : it->second;
        };
        io::StepInfo info{part("number"), part("title"), part("revision"), part("author")};
        if (info.number.empty()) info.number = to_utf8(from_utf8(options.step).stem());
        const auto report = io::export_step(document.body(), from_utf8(options.step), info);
        out["step"] = {{"file", options.step}, {"bytes", report.bytes}, {"same_when_read_back", true}};
        if (!options.json) std::printf("STEP    %s, %.1f KB, same geometry when read back\n", options.step.c_str(), static_cast<double>(report.bytes) / 1024);
    }
    if (options.json) std::cout << out.dump(2) << "\n";
    else {
        for (const std::string &n : notes) std::printf("Note    %s\n", n.c_str());
        for (const Json &p : problems) std::printf("Problem %s\n", p.get<std::string>().c_str());
        std::puts(good ? "Checks  all passed" : "Checks  FAILED");
    }
    return good ? 0 : 1;
}

// Assemblies and drawings have no commands yet, but their links can be checked.
int check_links(const std::string &title, const std::vector<std::pair<std::string, Link>> &links, const std::string &file, const Options &options) {
    Json list = Json::array();
    bool good = true;
    std::string lines;
    for (const auto &[name, link] : links) {
        const LinkState state = check_link(link, from_utf8(file));
        good = good && state == LinkState::Good;
        list.push_back({{"name", name}, {"path", link.path}, {"good", state == LinkState::Good}, {"text", describe(state, link)}});
        lines += (state == LinkState::Good ? "Link    " : "Problem ") + name + ": " + describe(state, link) + "\n";
    }
    if (options.json) std::cout << Json{{"ok", good}, {"links", list}}.dump(2) << "\n";
    else std::printf("%s\n%sChecks  %s\n", title.c_str(), lines.c_str(), good ? "all passed" : "FAILED");
    return good ? 0 : 1;
}

int run(const std::vector<std::string> &args) {
    const std::string command = args.size() > 1 ? args[1] : "";
    if (command.empty() || command == "help" || command == "--help") {
        std::fputs(kHelp, stdout);
        return command.empty() ? 2 : 0;
    }
    const Options options = parse(args);
    const auto need = [&](std::size_t n) {
        if (options.plain.size() != n) throw Error(std::string("Wrong number of file names.\n\n") + kHelp);
    };
    std::vector<std::string> notes;
    if (command == "commands") {
        std::cout << schema().dump(2) << "\n";
        return 0;
    }
    if (command == "run") {
        need(1);
        const Session session = run_script(options.plain[0], notes);
        return finish(session, options, notes);
    }
    if (command == "check") {
        need(1);
        const std::string &file = options.plain[0];
        if (ending(file) == ".vassembly") {
            const Assembly a = load_assembly(from_utf8(file));
            std::vector<std::pair<std::string, Link>> links;
            for (const Component &c : a.components) links.emplace_back(c.name, c.link);
            return check_links("Assembly with " + std::to_string(a.components.size()) + " components and " + std::to_string(a.joints.size()) + " joints", links, file, options);
        }
        if (ending(file) == ".vdrawing") {
            const Drawing d = load_drawing(from_utf8(file));
            return check_links("Drawing with " + std::to_string(d.sheets.size()) + " sheets", {{"model", d.model}}, file, options);
        }
        const Session session = open(file, notes);
        for (const std::string &e : other_editions(session.document().standards)) notes.push_back("This program has " + e + ". The part keeps its edition.");
        return finish(session, options, notes);
    }
    if (command == "convert") {
        need(2);
        Options to = options;
        const std::string e = ending(options.plain[1]);
        if (e == ".step" || e == ".stp") to.step = options.plain[1];
        else if (e == ".stl") to.stl = options.plain[1];
        else if (e == ".vpart") to.save = options.plain[1];
        else throw Error("\"" + options.plain[1] + "\" must end in .step, .stl or .vpart.");
        const Session session = open(options.plain[0], notes);
        return finish(session, to, notes);
    }
    if (command == "measure") {
        if (options.plain.size() != 2) need(3);
        return measure(open(options.plain[0], notes).document().body(), options);
    }
    if (command == "recover") {
        need(1);
        const Session session = Session::recover(from_utf8(options.plain[0]), notes);
        return finish(session, options, notes);
    }
    if (command == "profile") {
        need(2);
        Session session;
        if (ending(options.plain[0]) == ".json") {
            perf::Recorder::instance().clear();
            session = run_script(options.plain[0], notes);
        } else {
            Document fresh = document_from_json(to_json(load(from_utf8(options.plain[0])), true)); // without the stored results
            perf::Recorder::instance().clear();
            rebuild(fresh);
            session = Session(std::move(fresh));
        }
        const auto events = perf::Recorder::instance().snapshot();
        write_safely(from_utf8(options.plain[1]), perf::to_html(events, to_utf8(from_utf8(options.plain[0]).filename()), report_names(session.document())), false);
        const std::string trace = to_utf8(from_utf8(options.plain[1]).replace_extension(".trace.json"));
        write_safely(from_utf8(trace), perf::to_trace_json(events), false);
        std::printf("Wrote %s and %s\n", options.plain[1].c_str(), trace.c_str());
        return 0;
    }
    throw Error("Unknown command \"" + command + "\".\n\n" + kHelp);
}

} // namespace

int main(int argc, char **argv) {
    std::vector<std::string> args(argv, argv + argc);
#ifdef _WIN32
    // Windows passes the arguments in an old encoding that can't hold every file name, so ask for the original text.
    SetConsoleOutputCP(CP_UTF8);
    args.clear();
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 0; i < count; ++i) args.push_back(to_utf8(wide[i]));
    LocalFree(wide);
#endif
    try {
        return run(args);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Error: %s\n", error.what());
        return 1;
    }
}
