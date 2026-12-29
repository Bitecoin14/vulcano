// SPDX-License-Identifier: LGPL-2.1-or-later
//
// An imported file becomes a part of the document (an asset), so that nothing breaks when the original is moved. STEP files are
// read by vulcano-worker, because a damaged one can crash the kernel. The result comes back as a zip file.
#include "importing.hpp"

#include "base64.hpp"
#include "error.hpp"
#include "process.hpp"
#include "step.hpp"
#include "stl.hpp"
#include "perf.hpp"
#include "zip.hpp"

#include <random>

namespace cad {
namespace {

struct TemporaryFolder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("vulcano-" + std::to_string(std::random_device{}()) + std::to_string(std::random_device{}()));
    TemporaryFolder() { std::filesystem::create_directory(path); }
    ~TemporaryFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// The kernel can crash on a damaged file, so another process reads it.
geometry::Shape read_in_worker(const std::string &content, const std::string &name, std::vector<std::string> &notes) {
#ifdef _WIN32
    const char *const program = "vulcano-worker.exe";
#else
    const char *const program = "vulcano-worker";
#endif
    const Limits limits;
    const TemporaryFolder folder;
    const std::filesystem::path in = folder.path / "in.step", out = folder.path / "out.zip";
    write_safely(in, content, false);
    const auto read = [&] { return run_process(program_folder() / program, {"read-step", to_utf8(in), to_utf8(out), name, std::to_string(limits.memory)}, limits); };
    ProcessResult result = read();
    if (result.ended == Ended::Stuck) result = read(); // a virus scanner can hold a new program back
    if (result.ended == Ended::Stuck) throw Error(std::string("The program \"") + program + "\", which reads STEP files, does not respond. Try again, and check whether a virus scanner is blocking it.");
    if (result.ended == Ended::NotStarted) throw Error(std::string("The program \"") + program + "\", which reads STEP files, could not be started. Install the program again.");
    if (result.ended == Ended::TooSlow) throw Error("Reading the STEP file took longer than " + format(limits.seconds / 60) + " minutes, so it was stopped. The file is damaged or too large.");
    if (result.ended == Ended::Crashed || result.code != 0) throw Error("The STEP file could not be read: the kernel stopped working on it, or it needs more than " + format(static_cast<double>(limits.memory >> 30)) + " GB of memory. The file is probably damaged.");
    auto files = unzip(read_file(out));
    const Json state = Json::parse(files.at("state.json"));
    if (state.contains("error")) throw Error(state["error"].get<std::string>());
    notes = state.at("notes").get<std::vector<std::string>>();
    return geometry::restore({std::move(files.at("body.bin")), state.at("faces").get<std::vector<std::string>>()});
}

} // namespace

std::shared_ptr<const Asset> make_asset(std::string content) {
    auto asset = std::make_shared<Asset>();
    asset->mesh = !io::looks_like_step(content);
    if (asset->mesh && !io::looks_like_stl(content)) throw Error("This is neither a STEP nor an STL file, or it is damaged.");
    asset->key = fingerprint(content);
    asset->content = std::move(content);
    return asset;
}

void embed_file(Json &args) {
    if (!args.contains("file") || !args["file"].is_string() || args.contains("content")) return;
    const std::filesystem::path path = from_utf8(args["file"].get<std::string>());
    args["content"] = to_base64(read_file(path));
    args["file"] = to_utf8(path.filename()); // the folders on this computer are nobody else's business
}

void take_asset(Feature &feature, Json &args) {
    if (!args.contains("content")) return;
    feature.asset = make_asset(from_base64(args["content"].get<std::string>()));
    args.erase("content");
    args["file"] = to_utf8(from_utf8(args.value("file", std::string())).filename());
}

void update_import(Feature &feature, const Json &args) {
    if (!feature.asset) throw Error("The part file lacks the geometry of this import.");
    const std::string unit = args.value("unit", "");
    const std::string key = feature.asset->key + unit;
    if (feature.imported && feature.imported->key == key) return;
    perf::Zone zone(perf::Subsystem::ImportExport, feature.id);
    auto out = std::make_shared<Imported>();
    out->key = key;
    if (feature.asset->mesh) {
        if (args.contains("operation")) throw Error("An STL file contains only triangles, no solid. It can be shown and measured, but not joined or cut, so leave out \"operation\".");
        const double scale = unit.empty() ? 1 : to_length(evaluate("1 " + unit, {}), "unit");
        out->mesh = std::make_shared<const geometry::Mesh>(io::read_stl(feature.asset->content, scale));
        const geometry::MeshMeasures m = geometry::measure(*out->mesh);
        if (m.open) out->notes.push_back("The mesh is not closed: " + std::to_string(m.open) + " sides of triangles have no matching neighbour, so its volume is not reliable.");
        else if (m.volume < 0) out->notes.push_back("The mesh is inside out.");
    } else {
        if (!unit.empty()) throw Error("A STEP file contains its own unit, so leave out \"unit\".");
        out->shape = read_in_worker(feature.asset->content, feature.name, out->notes);
    }
    feature.imported = out;
}

} // namespace cad
