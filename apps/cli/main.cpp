// SPDX-License-Identifier: LGPL-2.1-or-later
// The command line (feature AI-02). Everything works without a window.
#include "describe.hpp"
#include "error.hpp"
#include "linked.hpp"
#include "server.hpp"
#include "perf_report.hpp"
#include "query.hpp"
#include "scene.hpp"
#include "session.hpp"
#include "step.hpp"
#include "stl.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
// after windows.h
#include <shellapi.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace cad;

namespace {

const char *const kHelp = R"(Usage:
  vulcano run <script.json> [options]     Run a list of commands and check the model
  vulcano check <part> [options]          Open a part, STEP or STL file and check it
  vulcano convert <from> <to> [options]   Turn a part, STEP or STL file into a part, STEP or STL file
  vulcano measure <part> <face> [<face>]  Measure a face, or the distance and angle between two. An edge is written as
                                          "face & face": the two faces that meet there
  vulcano find <part> <query>             Find faces or edges, such as '{"what": "edges", "side": "top"}'
  vulcano render <part> <picture.png>     Draw a picture. Options: --view, --size, --labels, --dimensions, --hidden,
                                          --highlight, --zoom
  vulcano profile <script.json or part> <report.html>
                                          Calculate everything and show where the time goes. Also writes
                                          <report>.trace.json for https://ui.perfetto.dev
  vulcano recover <journal> [options]     Restore the work from a recovery file
  vulcano commands                        Describe all commands as JSON Schema
  vulcano mcp [<part>] [options]          Let an AI client work on a part. The client starts this command itself and talks to it
                                          through standard input and output (Model Context Protocol). Opens no network port

Options:
  --save <part.vpart>     Save the part
  --step <file.step>      Export as STEP and compare the file with the model
  --stl <file.stl>        Export as STL, check the triangles and read the file back
  --tolerance <mm>        Largest distance between the STL file and the real surface. Default: 0.05
  --view <name>           For pictures: iso, front, back, left, right, top, bottom, iso_left, iso_back, iso_back_left, iso_below
  --size <width>x<height> For pictures, in pixels. Default: 900x700
  --labels                Number the faces, and print which is which
  --dimensions            Show the overall size
  --hidden                Also draw hidden edges, dashed
  --highlight <name>      Colour a face, or all faces of a feature. Can be repeated
  --zoom <name>           Fill the picture with a face, or with all faces of a feature. Can be repeated
  --allow <folder>        For mcp: files in this folder may be read and written. Can be repeated. Default: no files
  --ask                   For mcp: ask the user before every change. Needs a client that can show questions
  --read-only             For mcp: the AI can look, measure and try things out, but change nothing
  --json                  Print the result as JSON
)";

struct Options {
    std::vector<std::string> plain;
    std::string save, step, stl;
    double tolerance = 0.05;
    bool json = false;
    render::Options picture;
    mcp::Mode mode = mcp::Mode::Automatic;
    std::vector<std::filesystem::path> folders;
};

Options parse(const std::vector<std::string> &args) {
    Options o;
    for (std::size_t i = 2; i < args.size(); ++i) {
        const std::string &a = args[i];
        const auto next = [&](const char *what) -> const std::string & {
            if (++i >= args.size()) throw Error(a + " needs " + what + ".");
            return args[i];
        };
        if (a == "--json") o.json = true;
        else if (a == "--allow") o.folders.push_back(from_utf8(next("a folder")));
        else if (a == "--ask" || a == "--read-only" || a == "--automatic") {
            const mcp::Mode mode = a == "--ask" ? mcp::Mode::Ask : a == "--read-only" ? mcp::Mode::ReadOnly : mcp::Mode::Automatic;
            if (o.mode != mcp::Mode::Automatic && o.mode != mode) throw Error("--ask, --read-only and --automatic can't be combined.");
            o.mode = mode;
        } else if (a == "--labels") o.picture.labels = true;
        else if (a == "--dimensions") o.picture.dimensions = true;
        else if (a == "--hidden") o.picture.hidden = true;
        else if (a == "--view") o.picture.view = next("the name of a view");
        else if (a == "--highlight") o.picture.highlight.push_back(next("the name of a face or feature"));
        else if (a == "--zoom") o.picture.zoom.push_back(next("the name of a face or feature"));
        else if (a == "--size") {
            char rest = 0;
            if (std::sscanf(next("a size such as 900x700").c_str(), "%5dx%5d%c", &o.picture.width, &o.picture.height, &rest) != 2) throw Error("\"" + args[i] + "\" is not a size such as 900x700.");
        }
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

std::string text(const Json &v) { return "(" + short_text(v[0]) + ", " + short_text(v[1]) + ", " + short_text(v[2]) + ")"; }

int measure(const geometry::Shape &body, const Options &options) {
    const Json out = measure_items(body, {options.plain.begin() + 1, options.plain.end()});
    if (options.json) {
        std::cout << out.dump(2) << "\n";
        return 0;
    }
    const auto line = [&](const std::string &what, const std::string &value) { std::cout << what << std::string(10 - std::min<std::size_t>(what.size(), 9), ' ') << value << "\n"; };
    for (const Json &item : out["items"]) {
        const int pieces = item["pieces"];
        const std::string kind = item["kind"];
        line(item["what"].get<std::string>() + ":", kind + (pieces > 1 ? " in " + std::to_string(pieces) + " pieces" : ""));
        if (item.contains("area_mm2")) line("  Area", short_text(item["area_mm2"]) + " mm2");
        if (item.contains("length_mm")) line("  Length", short_text(item["length_mm"]) + " mm");
        if (item.contains("radius_mm")) line("  Radius", short_text(item["radius_mm"]) + " mm (diameter " + short_text(2 * item["radius_mm"].get<double>()) + " mm)");
        if (item.contains("direction")) line(kind == "flat face" ? "  Normal" : "  Axis", text(item["direction"]));
    }
    if (!out.contains("distance_mm")) return 0;
    std::cout << "Between them:\n";
    line("  Shortest", short_text(out["distance_mm"]) + " mm, from " + text(out["from_mm"]) + " to " + text(out["to_mm"]));
    if (out.contains("angle_deg")) line("  Angle", short_text(out["angle_deg"]) + " deg");
    if (out.contains("spacing_mm")) line("  Spacing", short_text(out["spacing_mm"]) + " mm between the parallel planes, axes or lines");
    return 0;
}

// Prints the model's measures and problems, writes the requested files, and returns the exit code.
int finish(const Session &session, const Options &options, std::vector<std::string> notes) {
    const Document &document = session.document();
    const ModelReport report = check_model(document, std::move(notes));
    Json out = report.json;
    const auto number = [](const Json &v) { return v.get<double>(); };
    const auto size = [&](const Json &m, int i) { return number(m["high_mm"][i]) - number(m["low_mm"][i]); };
    if (!options.json) {
        for (const Json &m : out.value("meshes", Json::array()))
            std::printf("Mesh    %s: %zu triangles, %s, %.3f x %.3f x %.3f mm, volume %.3f mm3\n", m["name"].get<std::string>().c_str(), m["triangles"].get<std::size_t>(), m["closed"].get<bool>() ? "closed" : "NOT closed", size(m, 0), size(m, 1), size(m, 2),
                        number(m["volume_mm3"]));
        if (out["bodies"].size() > 1)
            for (const Json &b : out["bodies"]) std::printf("Body    %s: volume %.3f mm3, %d faces\n", b["name"].get<std::string>().c_str(), number(b["volume_mm3"]), b["faces"].get<int>());
        for (const Json &s : out.value("sketches", Json::array())) {
            const int freedom = s["freedom"];
            const std::string state = freedom == 0 ? "fully defined" : std::to_string(freedom) + (freedom == 1 ? " value" : " values") + " can still change (" + listed(s["loose"].get<std::vector<std::string>>(), 5) + ")";
            const std::string outline = s["closed"].get<bool>() ? "Area " + format(std::round(number(s["area_mm2"]) * 1000) / 1000) + " mm2." : s["open"].get<std::string>();
            std::printf("Sketch  %s: %s. %s\n", s["name"].get<std::string>().c_str(), state.c_str(), outline.c_str());
        }
        if (out.contains("measures")) {
            const Json &m = out["measures"];
            std::printf("Size    %.3f x %.3f x %.3f mm\nVolume  %.3f mm3\nArea    %.3f mm2\n", size(m, 0), size(m, 1), size(m, 2), number(m["volume_mm3"]), number(m["area_mm2"]));
            if (m.contains("mass_kg")) std::printf("Mass    %.4f kg\n", number(m["mass_kg"]));
            std::printf("Faces   %d\n", m["faces"].get<int>());
        }
    }
    const Json &problems = report.json["problems"];
    const bool good = report.sound && report.as_wanted;
    if (!options.save.empty()) save(document, from_utf8(options.save));
    if (!options.stl.empty()) {
        if (!report.sound) throw Error("The model has problems, so it was not exported: " + problems[0].get<std::string>());
        const auto result = io::export_stl(document.body(), from_utf8(options.stl), {options.tolerance});
        out["stl"] = {{"file", options.stl}, {"bytes", result.bytes}, {"triangles", result.triangles}, {"deviation_mm", result.deviation}};
        if (!options.json) std::printf("STL     %s, %zu triangles, at most %.4f mm from the real surface\n", options.stl.c_str(), result.triangles, result.deviation);
    }
    if (!options.step.empty()) {
        if (!report.sound) throw Error("The model has problems, so it was not exported: " + problems[0].get<std::string>());
        const auto part = [&](const char *name) {
            const auto it = document.part.find(name);
            return it == document.part.end() ? std::string() : it->second;
        };
        io::StepInfo info{part("number"), part("title"), part("revision"), part("author")};
        if (info.number.empty()) info.number = to_utf8(from_utf8(options.step).stem());
        const auto result = io::export_step(document.body(), from_utf8(options.step), info);
        out["step"] = {{"file", options.step}, {"bytes", result.bytes}, {"same_when_read_back", true}};
        if (!options.json) std::printf("STEP    %s, %.1f KB, same geometry when read back\n", options.step.c_str(), static_cast<double>(result.bytes) / 1024);
    }
    if (options.json) std::cout << out.dump(2) << "\n";
    else {
        for (const Json &n : out["notes"]) std::printf("Note    %s\n", n.get<std::string>().c_str());
        for (const Json &p : problems) std::printf("Problem %s\n", p.get<std::string>().c_str());
        for (const Json &c : out.value("design_checks", Json::array())) std::printf("%s %s: %s\n", c["passed"].get<bool>() ? "Passed " : "Failed ", c["name"].get<std::string>().c_str(), c["text"].get<std::string>().c_str());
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

// Messages must be the only thing on standard output, but the geometry kernel sometimes writes there as well. So the server keeps
// the real output for itself, and everything else goes to the error output.
int serve(const Options &options) {
    std::ios::sync_with_stdio(false); // reads long messages much faster
#ifdef _WIN32
    const int real = _dup(1);
    if (real < 0 || _dup2(2, 1) != 0) throw Error("The standard output can't be used.");
    _setmode(real, _O_BINARY), _setmode(0, _O_BINARY); // no changed line ends
    std::FILE *out = _fdopen(real, "wb");
#else
    const int real = fcntl(1, F_DUPFD_CLOEXEC, 3);
    if (real < 0 || dup2(2, 1) != 1) throw Error("The standard output can't be used.");
    std::FILE *out = fdopen(real, "wb");
#endif
    if (!out) throw Error("The standard output can't be used.");
    mcp::Tools tools(mcp::Access(options.mode, options.folders));
    if (!options.plain.empty()) tools.open(from_utf8(options.plain[0]));
    mcp::Server(
        tools, [](std::string &line) { return static_cast<bool>(std::getline(std::cin, line)); },
        [&](const std::string &line) {
            std::fwrite(line.data(), 1, line.size(), out);
            std::fputc('\n', out);
            std::fflush(out);
        })
        .run();
    std::fclose(out);
    return 0;
}

// Chooses the command. The number that is returned becomes the exit code of the program.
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
    if (command == "mcp") {
        if (options.plain.size() > 1) need(1);
        return serve(options);
    }
    if (command == "find") {
        need(2);
        const Json query = Json::parse(options.plain[1], nullptr, false);
        if (query.is_discarded()) throw Error("The query is not valid JSON. An example: {\"what\": \"edges\", \"side\": \"top\"}");
        std::cout << find_geometry(open(options.plain[0], notes).document(), query).dump(2) << "\n";
        return 0;
    }
    if (command == "render") {
        need(2);
        if (ending(options.plain[1]) != ".png") throw Error("\"" + options.plain[1] + "\" must end in .png.");
        const Session session = ending(options.plain[0]) == ".json" ? run_script(options.plain[0], notes) : open(options.plain[0], notes);
        const render::Drawn drawn = render::draw(scene(session.document(), std::max(options.picture.width, options.picture.height)), options.picture);
        write_safely(from_utf8(options.plain[1]), render::png(drawn.picture), false);
        Json tags = Json::array();
        for (const render::Tag &t : drawn.tags) tags.push_back({{"number", t.number}, {"face", t.face}});
        if (options.json) std::cout << Json{{"file", options.plain[1]}, {"faces", tags}}.dump(2) << "\n";
        else {
            std::printf("Wrote %s\n", options.plain[1].c_str());
            for (const render::Tag &t : drawn.tags) std::printf("%3d  %s\n", t.number, t.face.c_str());
        }
        return 0;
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
