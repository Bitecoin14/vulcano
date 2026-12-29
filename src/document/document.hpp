// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The part. Everything in this program either changes a Document or shows one. docs/ARCHITECTURE.md explains how it is used.
#pragma once
#include "definitions.hpp"
#include "files.hpp"
#include "geometry.hpp"
#include "mesh.hpp"
#include "sketch.hpp"
#include "standards.hpp"

#include <cstdint>
#include <filesystem>
#include <map>

namespace cad {

struct Parameter {
    std::string name, expression;
};

// A solved sketch.
struct SketchResult {
    geometry::Frame frame;
    sketch::Solution solution;
    sketch::Profile profile;
    std::string open; // why there is no closed outline, or empty
};

// An imported file. The part file contains it, because it can't be calculated from anything else.
struct Asset {
    std::string content, key;
    bool mesh = false; // STL; otherwise STEP
};
// What was read from it: a solid or a mesh.
struct Imported {
    std::string key;
    geometry::Shape shape;
    std::shared_ptr<const geometry::Mesh> mesh;
    std::vector<std::string> notes;
};

struct Feature {
    std::uint32_t id = 0;
    std::string name, type;
    Json args;                   // as given, with expressions
    std::vector<EdgeRef> picked; // the edges that "edges" stood for when it was picked
    sketch::Memory placed;       // sketches: where the shapes were after the last solve
    std::shared_ptr<const Asset> asset; // imports only

    // The result. Failed features stay in the tree, and the body passes through them unchanged.
    std::string problem; // empty if the feature works
    std::vector<std::string> warnings;
    std::shared_ptr<const SketchResult> sketch; // sketches only; null if it has a problem
    std::shared_ptr<const Imported> imported;   // imports only
    std::string target;               // the body it makes or changes; empty for sketches and meshes
    std::vector<std::string> used_up; // bodies that are gone after it, because it combined them
    geometry::Shape body;  // the target after this feature
    bool combined = false; // has no shape of its own: it was cut together with a later feature, or the part was just opened
    std::string key;       // stands for everything the result depends on
    // Nanoseconds for its last calculation. 0 if there was none since the part was opened. What was cut together shares its time by the
    // number of cuts. Only for showing: it is not saved, and nothing depends on it.
    std::uint64_t took = 0;
};

// A part can have several bodies. Each has the name of the feature that made it.
struct Body {
    std::string name;
    geometry::Shape shape;
};

// A rule that the finished part must meet (feature DC-09). "args" are the values of "set_check" without the name.
struct DesignCheck {
    std::string name;
    Json args;
};

// A part. Copies are cheap because shapes are shared, so undo simply keeps older copies.
struct Document {
    std::string id; // given by the session, and the same for all versions of the document
    Standards standards = current_standards();
    std::map<std::string, std::string> part; // number, title, material, density, revision, author
    std::vector<Parameter> parameters;
    std::vector<Feature> features;
    std::vector<DesignCheck> checks;
    std::map<std::string, int> counters; // for automatic names; never reused, so a reference can't hit the wrong feature
    std::uint32_t next_id = 1;

    // The bodies after the first features, in the order in which they were made.
    std::vector<Body> bodies(std::size_t first = static_cast<std::size_t>(-1)) const;
    geometry::Shape body() const; // all of them in one shape, for measuring and export
    Feature *find(const std::string &name);
    const Feature *find(const std::string &name) const { return const_cast<Document *>(this)->find(name); }
    std::vector<std::string> feature_names() const;
};

// All parameter values. Throws Error for unknown names, wrong units and circles.
std::map<std::string, Quantity> parameter_values(const Document &document);
ParameterLookup lookup_in(const std::map<std::string, Quantity> &values);

// Throws Error if the values of a check don't fit together. Faces may still be missing.
void validate_check(const Document &document, const DesignCheck &check);
struct CheckResult {
    std::string name;
    bool good = false;
    double value = 0;  // as measured: mm, mm2, mm3, kg or degrees. 0 if it could not be measured
    std::string text;  // such as "The size in x is 120 mm, but may be at most 100 mm."
};
// Measures the finished part and compares it with all its design checks.
std::vector<CheckResult> run_checks(const Document &document);

// Calculates every feature whose result is missing or out of date, or only the first ones. Cuts that follow each other are
// made in one operation.
void rebuild(Document &document, std::size_t only_first = static_cast<std::size_t>(-1));

// Finds the edges described by the "edges" value of a feature. The features before it must be up to date. If there are several
// bodies, "body" chooses one; if it is empty, the faces do.
struct Picked {
    std::vector<EdgeRef> edges;
    std::string body; // empty if there is only one
};
Picked pick_edges(const Document &document, std::size_t feature, const Json &selectors, const std::string &body);

// Prepares the shapes and constraints of a sketch after a change: gives new ones a name, and joins points of the shapes from
// "first_new" on that lie in the same place as others.
void arrange_sketch(Document &document, Feature &sketch, std::size_t first_new, bool join);
Json &sketch_item(Feature &sketch, const std::string &name); // a shape or constraint; throws Error if there is none
// Removes shapes and constraints. Returns the names of constraints that had to go as well.
std::vector<std::string> remove_items(Feature &sketch, const std::vector<std::string> &names);

// Imports. "embed_file" reads the file that "file" names and puts its content into the values; "take_asset" moves it from there
// into the feature.
std::shared_ptr<const Asset> make_asset(std::string content);
void embed_file(Json &args);
void take_asset(Feature &feature, Json &args);

// Two different texts practically never have the same one.
std::string fingerprint(const std::string &text);

// What a feature costs. "bytes" is an estimate that counts shared parts once, for the feature that made them.
struct FeatureCost {
    std::string name, type;
    double ms = 0; // 0 if it was not calculated since the part was opened
    std::size_t bytes = 0;
};
std::vector<FeatureCost> feature_costs(const Document &document);
void calculate_again(Document &document); // everything, to find out how long it takes
std::string feature_of(const std::string &face); // the feature that made it: "hole1.2/side" comes from "hole1"

// For the performance report, such as "hole1 to hole50, cut together".
std::map<std::uint32_t, std::string> report_names(const Document &document);

// The model as readable JSON, with everything needed to rebuild the part. Imported files are only named, unless "with_assets".
Json to_json(const Document &document, bool with_assets = false);
// Checks everything; the caller rebuilds. "files" holds the imported files if they are not in the JSON.
Document document_from_json(const Json &json, const std::map<std::string, std::string> &files = {});

// The native file (feature IO-01): a zip with model.json, imported files, and the finished shape so that it opens quickly. The
// shape is only used if it belongs to exactly this model, kernel and program. A plain model.json can be opened as well.
void save(const Document &document, const std::filesystem::path &path);
Document load(const std::filesystem::path &path);

} // namespace cad
