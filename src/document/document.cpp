// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Three subjects: calculating what is out of date (prepare, outdated, rebuild), finding the edges a user means (pick_edges), and
// our own files (to_json, document_from_json, save, load). The README in this folder explains rebuild step by step.
#include "document.hpp"

#include "base64.hpp"
#include "error.hpp"
#include "importing.hpp"
#include "linked.hpp"
#include "perf.hpp"
#include "scene.hpp"
#include "sketches.hpp"
#include "zip.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace cad {
namespace {

Vec3 vec(const Json &v) { return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()}; }
Vec3 vec_or(const Json &args, const char *name, const Vec3 &otherwise) { return args.contains(name) ? vec(args[name]) : otherwise; }

std::string operation(const Json &args) { return args.value("operation", "join"); }
bool is_mesh(const Feature &f) { return f.asset && f.asset->mesh; }
bool makes_solid(const Feature &f) { return f.type != "sketch" && f.type != "hole" && f.type != "fillet" && f.type != "chamfer" && f.type != "combine" && !is_mesh(f); }
bool only_cuts(const Feature &f) { return f.type == "hole" || (makes_solid(f) && operation(f.args) == "cut"); }

// Increase this when a feature gives a different result than before, so that finished shapes in older files are not used.
constexpr int kResultVersion = 2;
constexpr const char *kState = "cache/state.json";
std::string body_file(const std::string &body) { return "cache/" + body + ".bin"; }

Json edge_json(const EdgeRef &ref) {
    return {{"faces", ref.faces}, {"ends", ref.ends}, {"curve", ref.curve_type}, {"position", {ref.position.x, ref.position.y, ref.position.z}}, {"length", ref.length}};
}

EdgeRef edge_from_json(const Json &j) {
    EdgeRef ref;
    j.at("faces").get_to(ref.faces);
    j.at("ends").get_to(ref.ends);
    j.at("curve").get_to(ref.curve_type);
    ref.position = vec(j.at("position"));
    j.at("length").get_to(ref.length);
    return ref;
}

geometry::Shape primitive(const Feature &f, const Json &a) {
    if (f.type == "box") return geometry::make_box(vec_or(a, "corner", {}), vec(a["size"]), f.name);
    if (f.type == "cylinder") return geometry::make_cylinder(vec_or(a, "centre", {}), vec_or(a, "direction", {0, 0, 1}), a["diameter"], a["height"], f.name);
    if (f.type == "cone") return geometry::make_cone(vec_or(a, "centre", {}), vec_or(a, "direction", {0, 0, 1}), a["diameter"], a.value("top_diameter", 0.0), a["height"], f.name);
    if (f.type == "torus") return geometry::make_torus(vec_or(a, "centre", {}), vec_or(a, "direction", {0, 0, 1}), a["diameter"], a["thickness"], f.name);
    if (f.type == "sphere") return geometry::make_sphere(vec_or(a, "centre", {}), a["diameter"], f.name);
    throw Error("Unknown feature type \"" + f.type + "\".");
}

geometry::Shape solid(const Document &document, Feature &f, const Json &a, const geometry::Shape &body) {
    if (f.type == "import") {
        update_import(f, a);
        return f.imported->shape;
    }
    return f.type == "extrude" || f.type == "revolve" ? sweep_sketch(document, f, a, body) : primitive(f, a);
}

std::vector<geometry::Shape> cutting_tools(const Document &document, Feature &f, const Json &a, const geometry::Shape &body) {
    if (f.type != "hole") return {solid(document, f, a, body)};
    std::vector<geometry::Shape> out;
    const Json &places = a["at"];
    for (std::size_t i = 0; i < places.size(); ++i) {
        const Vec3 at = vec(places[i]);
        const std::string name = places.size() == 1 ? f.name : f.name + "." + std::to_string(i + 1);
        out.push_back(geometry::make_cylinder(at, vec_or(a, "direction", {0, 0, -1}), a["diameter"], a.contains("depth") ? a["depth"].get<double>() : geometry::reach(body, at), name));
    }
    return out;
}

using Shapes = std::map<std::string, geometry::Shape>; // the bodies at one point of the feature tree

struct Step {
    Json args;
    std::string key, problem;
    std::string target;                          // the body it makes or changes
    std::vector<std::string> reads, tools, used_up; // bodies it needs, those it combines with the target, and those that are gone afterwards
};

geometry::Shape combine(const Step &step, geometry::Shape body, const Shapes &shapes, std::vector<std::string> &warnings) {
    std::vector<geometry::Shape> tools;
    for (const std::string &name : step.tools) {
        const auto it = shapes.find(name);
        if (it == shapes.end() || !it->second) throw Error("The body \"" + name + "\" has no shape, because the feature that makes it does not work.");
        tools.push_back(it->second);
    }
    const std::string what = operation(step.args);
    if (what == "cut") {
        const geometry::BooleanResult result = geometry::cut(body, tools);
        if (!result.failed.empty()) throw Error("The kernel gave a wrong result for this cut, so it was not used. Moving or resizing a body slightly may help.");
        for (const int t : result.no_effect) warnings.push_back("\"" + step.tools[static_cast<std::size_t>(t)] + "\" cuts nothing away.");
        return result.shape;
    }
    for (const geometry::Shape &tool : tools) body = what == "join" ? geometry::join(body, tool) : geometry::intersect(body, tool);
    return body;
}

geometry::Shape build(const Document &document, Feature &f, const Step &step, const geometry::Shape &body, const Shapes &shapes, std::vector<std::string> &warnings) {
    const Json &a = step.args;
    if (f.type == "fillet" || f.type == "chamfer" || f.type == "combine") {
        if (!body) throw Error("There is no body yet.");
        if (f.type == "combine") return combine(step, body, shapes, warnings);
        if (f.type == "fillet") return geometry::fillet(body, f.picked, a["radius"], f.name);
        const bool two = a.contains("second_distance"), angle = a.contains("angle"), side = a.contains("side");
        if (two && angle) throw Error("Give a second distance or an angle, not both.");
        if (two && !(a["second_distance"].get<double>() > 0)) throw Error("The second distance must be greater than 0.");
        if (angle && !(a["angle"].get<double>() > 0)) throw Error("The angle must be greater than 0.");
        if ((two || angle) && !side) throw Error("\"side\" is missing: the name of the face on which \"distance\" is measured.");
        return geometry::chamfer(body, f.picked, {a["distance"], a.value("second_distance", 0.0), a.value("angle", 0.0), two || angle ? a["side"].get<std::string>() : std::string()}, f.name);
    }
    const std::string what = operation(a);
    if (!body && what != "join" && what != "new") throw Error("There is no body to " + what + " yet.");
    const geometry::Shape shape = solid(document, f, a, body);
    return !body ? shape : what == "join" ? geometry::join(body, shape) : geometry::intersect(body, shape);
}

// Decides which body a feature changes. "alive" are the bodies before it.
void choose_bodies(const Feature &f, Step &step, const std::vector<std::string> &alive) {
    const auto existing = [&](const std::string &name) {
        if (std::find(alive.begin(), alive.end(), name) == alive.end()) throw Error("There is no body called \"" + name + "\" at this point." + did_you_mean(name, alive));
        return name;
    };
    const std::string wanted = f.args.value("body", "");
    if (f.type == "sketch") {
        if (!on_origin_plane(f.args)) step.reads = wanted.empty() ? alive : std::vector<std::string>{existing(wanted)};
        return;
    }
    if (is_mesh(f)) { // lies next to the bodies
        if (!wanted.empty()) throw Error("An STL file contains only triangles, no solid, so it can't change a body. Leave out \"body\".");
        return;
    }
    const bool makes = makes_solid(f);
    const std::string what = f.type == "hole" ? "cut" : operation(f.args);
    if (makes && (what == "new" || (alive.empty() && what == "join" && wanted.empty()))) {
        if (!wanted.empty()) throw Error("A new body has the name of its feature, so leave out \"body\".");
        step.target = f.name;
        return;
    }
    if (alive.empty()) throw Error(makes || f.type == "hole" ? "There is no body to " + what + " yet." : "There is no body yet.");
    if (wanted.empty() && alive.size() > 1)
        throw Error("There are " + std::to_string(alive.size()) + " bodies: " + listed(alive) + ". Add \"body\" to say which one changes" + (makes ? ", or \"operation\": \"new\" to start another one." : "."));
    step.target = wanted.empty() ? alive[0] : existing(wanted);
    step.reads = {step.target};
    if (f.type != "combine") return;
    const Json &tools = f.args["tools"];
    step.tools = tools.is_string() ? std::vector<std::string>{tools.get<std::string>()} : tools.get<std::vector<std::string>>();
    for (const std::string &tool : step.tools) {
        if (std::find(step.reads.begin(), step.reads.end(), existing(tool)) != step.reads.end()) throw Error("\"" + tool + "\" is named twice. A body can only be combined with others.");
        step.reads.push_back(tool);
    }
    if (!f.args.value("keep", false)) step.used_up = step.tools;
}

std::vector<std::string> notes(const Feature &f) { return f.imported ? f.imported->notes : std::vector<std::string>(); }

void finish(Feature &f, const Step &step, const geometry::Shape &body, std::string problem = {}, std::vector<std::string> warnings = {}, bool combined = false) {
    f.key = step.key;
    f.target = step.target;
    f.used_up = problem.empty() ? step.used_up : std::vector<std::string>(); // if it fails, the others are still there
    f.body = combined ? geometry::Shape() : body;
    f.combined = combined;
    f.problem = std::move(problem);
    f.warnings = std::move(warnings);
}

// Notes how long the calculation of a feature takes, until the end of the block.
class Stopwatch {
public:
    explicit Stopwatch(Feature &feature) : feature_(feature), start_(perf::now_ns()) {}
    ~Stopwatch() { feature_.took = std::max<std::uint64_t>(1, perf::now_ns() - start_); }
    Stopwatch(const Stopwatch &) = delete;
    Stopwatch &operator=(const Stopwatch &) = delete;

private:
    Feature &feature_;
    std::uint64_t start_;
};

// One that doesn't lie on a face doesn't depend on any body.
bool is_free_sketch(const Feature &f) { return f.type == "sketch" && on_origin_plane(f.args); }

void update_sketch(Feature &f, const Step &step, const std::vector<Body> &bodies) {
    if (f.key == step.key) return;
    perf::Zone zone(perf::Subsystem::Commands, f.id);
    const Stopwatch time(f);
    f.key = step.key, f.problem = step.problem, f.warnings.clear(), f.sketch = nullptr;
    if (f.problem.empty()) try {
            solve_sketch(f, step.args, bodies);
        } catch (const Error &error) {
            f.problem = error.what();
        }
    if (!f.problem.empty()) zone.set_result(perf::Result::Failed);
}

// Cuts features first..last-1 in one operation. Free sketches between them are skipped. Returns false if that is not possible and they have to go one by one.
bool cut_run(Document &document, const std::vector<Step> &steps, std::size_t first, std::size_t last, Shapes &shapes) {
    geometry::Shape &body = shapes[steps[first].target];
    auto &features = document.features;
    const bool alone = last - first == 1;
    perf::Zone zone(perf::Subsystem::Commands, features[last - 1].id);
    const std::uint64_t start = perf::now_ns();
    try {
        if (!body) throw Error("There is no body to cut yet.");
        std::vector<geometry::Shape> tools;
        std::vector<std::size_t> owner;
        for (std::size_t i = first; i < last; ++i) {
            if (features[i].type == "sketch") continue;
            for (geometry::Shape &tool : cutting_tools(document, features[i], steps[i].args, body)) tools.push_back(std::move(tool)), owner.push_back(i);
        }
        const geometry::BooleanResult result = geometry::cut(body, tools);
        if (!result.failed.empty()) {
            if (!alone) return false;
            throw Error("The kernel gave a wrong result for this cut, so it was not used. Moving or resizing it slightly may help.");
        }
        std::vector<std::vector<std::string>> warnings(last - first);
        for (std::size_t i = first; i < last; ++i) warnings[i - first] = notes(features[i]);
        for (const int t : result.no_effect) {
            const std::size_t i = owner[static_cast<std::size_t>(t)];
            const auto number = 1 + static_cast<std::size_t>(t) - static_cast<std::size_t>(std::find(owner.begin(), owner.end(), i) - owner.begin());
            const bool several = std::count(owner.begin(), owner.end(), i) > 1;
            warnings[i - first].push_back((several ? "Cut number " + std::to_string(number) : "This cut") + " leaves no trace: it misses the body or lies inside another cut.");
        }
        body = result.shape;
        for (std::size_t i = first; i < last; ++i) {
            if (features[i].type != "sketch") finish(features[i], steps[i], body, {}, std::move(warnings[i - first]), i + 1 < last);
        }
        const std::uint64_t all = perf::now_ns() - start;
        for (std::size_t i = first; i < last; ++i)
            if (const auto cuts = static_cast<std::uint64_t>(std::count(owner.begin(), owner.end(), i))) features[i].took = std::max<std::uint64_t>(1, all * cuts / owner.size());
    } catch (const Error &error) {
        if (!alone) return false; // find out which one it was
        zone.set_result(perf::Result::Failed);
        finish(features[first], steps[first], body, error.what());
        features[first].took = perf::now_ns() - start;
    }
    return true;
}

Json numbers(const geometry::Frame &f) { return {f.origin.x, f.origin.y, f.origin.z, f.x.x, f.x.y, f.x.z, f.y.x, f.y.y, f.y.z, f.normal.x, f.normal.y, f.normal.z}; }
geometry::Frame frame_from(const Json &j) {
    const auto n = j.get<std::vector<double>>();
    return {{n.at(0), n.at(1), n.at(2)}, {n.at(3), n.at(4), n.at(5)}, {n.at(6), n.at(7), n.at(8)}, {n.at(9), n.at(10), n.at(11)}};
}

} // namespace

std::string fingerprint(const std::string &text) { // FNV-1a and a second one like it
    std::uint64_t a = 14695981039346656037ull, b = 1099511628211ull;
    for (const char c : text) {
        a = (a ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        b = (b + static_cast<unsigned char>(c)) * 6364136223846793005ull + 1442695040888963407ull;
    }
    return std::to_string(a) + "-" + std::to_string(b);
}

Feature *Document::find(const std::string &name) {
    const auto it = std::find_if(features.begin(), features.end(), [&](const Feature &f) { return f.name == name; });
    return it == features.end() ? nullptr : &*it;
}

std::vector<std::string> Document::feature_names() const {
    std::vector<std::string> out;
    for (const Feature &f : features) out.push_back(f.name);
    return out;
}

std::vector<Body> Document::bodies(std::size_t first) const {
    std::vector<Body> out;
    const auto called = [&](const std::string &name) { return std::find_if(out.begin(), out.end(), [&](const Body &b) { return b.name == name; }); };
    for (std::size_t i = 0; i < std::min(first, features.size()); ++i) {
        const Feature &f = features[i];
        if (f.target.empty()) continue;
        if (called(f.target) == out.end()) out.push_back({f.target, {}});
        if (!f.combined) called(f.target)->shape = f.body;
        for (const std::string &name : f.used_up)
            if (const auto gone = called(name); gone != out.end()) out.erase(gone);
    }
    std::erase_if(out, [](const Body &b) { return !b.shape; }); // the feature that makes it does not work
    return out;
}

geometry::Shape Document::body() const {
    std::vector<geometry::Shape> shapes;
    for (Body &b : bodies()) shapes.push_back(std::move(b.shape));
    return geometry::together(shapes);
}

std::map<std::string, Quantity> parameter_values(const Document &document) {
    std::map<std::string, Quantity> values;
    std::set<std::string> busy;
    std::vector<std::string> names;
    for (const Parameter &p : document.parameters) names.push_back(p.name);
    std::function<Quantity(const std::string &)> value = [&](const std::string &name) -> Quantity {
        if (const auto known = values.find(name); known != values.end()) return known->second;
        const auto p = std::find_if(document.parameters.begin(), document.parameters.end(), [&](const Parameter &q) { return q.name == name; });
        if (p == document.parameters.end()) throw Error("There is no parameter called \"" + name + "\"." + did_you_mean(name, names));
        if (busy.size() > 200) throw Error("Parameters depend on each other in a chain of more than 200.");
        if (!busy.insert(name).second) throw Error("The parameter \"" + name + "\" depends on itself.");
        const Quantity q = evaluate(p->expression, value);
        busy.erase(name);
        return values[name] = q;
    };
    for (const std::string &name : names) value(name);
    return values;
}

ParameterLookup lookup_in(const std::map<std::string, Quantity> &values) {
    return [&values](const std::string &name) {
        const auto it = values.find(name);
        if (it != values.end()) return it->second;
        std::vector<std::string> names;
        for (const auto &[n, q] : values) names.push_back(n);
        throw Error("There is no parameter called \"" + name + "\"." + did_you_mean(name, names));
    };
}

// Calculates the values and fingerprints of the first features, finds out which bodies they change, and solves the sketches that
// don't depend on a body.
static std::vector<Step> prepare(Document &document, std::size_t count) {
    const auto values = parameter_values(document);
    auto &features = document.features;
    std::vector<Step> steps(count);
    std::map<std::string, std::string> state, sketch_keys; // the fingerprint of every body so far, and of every sketch
    std::vector<std::string> alive;
    for (std::size_t i = 0; i < count; ++i) {
        Feature &f = features[i];
        Step &step = steps[i];
        Json picked = Json::array();
        for (const EdgeRef &ref : f.picked) picked.push_back(edge_json(ref));
        try {
            choose_bodies(f, step, alive);
            step.args = resolve(*find_definition(f.type), f.args, lookup_in(values));
        } catch (const Error &error) {
            step.problem = error.what();
        }
        std::string text = "start";
        for (const std::string &name : step.reads) text += "/" + name + ":" + state[name];
        text += "/" + f.type + "/" + f.name + ">" + step.target + step.args.dump() + picked.dump() + step.problem;
        if (f.asset) text += f.asset->key;
        if (f.args.contains("sketch")) text += sketch_keys[f.args["sketch"].get<std::string>()];
        step.key = fingerprint(text);
        if (f.type == "sketch") {
            sketch_keys[f.name] = step.key;
            if (is_free_sketch(f)) update_sketch(f, step, {});
        }
        if (step.target.empty()) continue;
        state[step.target] = step.key;
        if (std::find(alive.begin(), alive.end(), step.target) == alive.end()) alive.push_back(step.target);
        for (const std::string &name : step.used_up) std::erase(alive, name);
    }
    return steps;
}

// Which features have to be calculated: those that changed, and those that have no shape of their own although it is needed now.
static std::vector<bool> outdated(const std::vector<Feature> &features, const std::vector<Step> &steps) {
    std::set<std::string> needed; // first, the bodies that exist at the end
    for (std::size_t i = 0; i < steps.size(); ++i) {
        if (!steps[i].target.empty()) needed.insert(steps[i].target);
        for (const std::string &name : features[i].key == steps[i].key ? features[i].used_up : steps[i].used_up) needed.erase(name);
    }
    std::vector<bool> again(steps.size());
    for (std::size_t i = steps.size(); i-- > 0;) {
        const Feature &f = features[i];
        const Step &step = steps[i];
        again[i] = f.key != step.key || (f.combined && needed.count(step.target) > 0);
        if (again[i] || !f.combined) needed.erase(step.target); // it supplies this one
        if (again[i]) needed.insert(step.reads.begin(), step.reads.end());
    }
    return again;
}

// Goes through the features in order. "shapes" always holds the bodies as they are after the features so far. For each feature
// there are five cases: a sketch is solved; one that is up to date only supplies its body; one with wrong values keeps its problem;
// cuts are collected and made together; everything else goes through build.
void rebuild(Document &document, std::size_t only_first) {
    perf::Zone zone(perf::Subsystem::Commands);
    auto &features = document.features;
    const std::size_t count = std::min(only_first, features.size());
    const std::vector<Step> steps = prepare(document, count);
    const std::vector<bool> again = outdated(features, steps);

    Shapes shapes;
    for (std::size_t i = 0; i < count;) {
        Feature &f = features[i];
        const Step &step = steps[i];
        if (f.type == "sketch") {
            std::vector<Body> bodies;
            for (const std::string &name : step.reads) bodies.push_back({name, shapes[name]});
            update_sketch(f, step, bodies);
            ++i;
            continue;
        }
        if (!again[i]) {
            if (!step.target.empty() && !f.combined) shapes[step.target] = f.body;
            ++i;
            continue;
        }
        if (!step.problem.empty()) {
            finish(f, step, step.target.empty() ? geometry::Shape() : shapes[step.target], step.problem);
            ++i;
            continue;
        }
        if (only_cuts(f)) {
            std::size_t end = i + 1;
            for (std::size_t k = end; k < count; ++k) {
                if (is_free_sketch(features[k])) continue;
                if (!again[k] || !steps[k].problem.empty() || !only_cuts(features[k]) || steps[k].target != step.target) break;
                end = k + 1;
            }
            if (!cut_run(document, steps, i, end, shapes))
                for (std::size_t k = i; k < end; ++k)
                    if (features[k].type != "sketch") cut_run(document, steps, k, k + 1, shapes);
            i = end;
            continue;
        }
        perf::Zone feature_zone(perf::Subsystem::Commands, f.id);
        const Stopwatch time(f);
        try {
            std::vector<std::string> warnings;
            geometry::Shape shape;
            if (is_mesh(f)) update_import(f, step.args);
            else shape = build(document, f, step, shapes[step.target], shapes, warnings);
            for (std::string &note : notes(f)) warnings.push_back(std::move(note));
            finish(f, step, shape, {}, std::move(warnings));
            if (!step.target.empty()) shapes[step.target] = shape;
        } catch (const Error &error) {
            feature_zone.set_result(perf::Result::Failed);
            finish(f, step, step.target.empty() ? geometry::Shape() : shapes[step.target], error.what());
        }
        ++i;
    }
}

// The body to which all these faces belong.
static Body body_with(const std::vector<Body> &bodies, const Json &selectors) {
    if (bodies.size() == 1) return bodies[0];
    std::set<std::string> wanted;
    for (const Json &s : selectors) {
        if (s.contains("face")) wanted.insert(s["face"].get<std::string>());
        else wanted.insert({s["between"][0].get<std::string>(), s["between"][1].get<std::string>()});
    }
    std::vector<Body> found;
    std::vector<std::string> names;
    std::set<std::string> all;
    for (const Body &b : bodies) {
        const auto list = geometry::face_names(b.shape); // in alphabetical order, like "wanted"
        all.insert(list.begin(), list.end());
        if (std::includes(list.begin(), list.end(), wanted.begin(), wanted.end())) found.push_back(b), names.push_back(b.name);
    }
    if (found.size() == 1) return found[0];
    if (found.size() > 1) throw Error("These faces exist in several bodies: " + listed(names) + ". Add \"body\" to choose one.");
    for (const std::string &face : wanted)
        if (!all.count(face)) throw Error("There is no face called \"" + face + "\"." + did_you_mean(face, {all.begin(), all.end()}));
    throw Error("These edges belong to different bodies. Use one step for each body.");
}

// First finds the body, then for every selector the edges that lie between its faces. If more fit than the user can have meant, it
// asks for "near" or "all" and doesn't guess. What is stored are references by name, see geometry/naming.hpp.
Picked pick_edges(const Document &document, std::size_t feature, const Json &selectors, const std::string &wanted) {
    std::vector<Body> bodies = document.bodies(feature);
    if (bodies.empty()) throw Error("There is no body yet, so there are no edges to pick.");
    const bool several = bodies.size() > 1;
    if (!wanted.empty()) {
        std::vector<std::string> known;
        for (const Body &b : bodies) known.push_back(b.name);
        std::erase_if(bodies, [&](const Body &b) { return b.name != wanted; });
        if (bodies.empty()) throw Error("There is no body called \"" + wanted + "\" at this point." + did_you_mean(wanted, known));
    }
    const auto [body_name, body] = body_with(bodies, selectors);
    const auto values = parameter_values(document);
    const std::vector<std::string> names = geometry::face_names(body);
    const auto face = [&](const Json &name) {
        const std::string text = name.get<std::string>();
        if (std::find(names.begin(), names.end(), text) == names.end()) throw Error("There is no face called \"" + text + "\"." + did_you_mean(text, names));
        return text;
    };
    std::vector<EdgeRef> out;
    for (const Json &s : selectors) {
        const bool whole_face = s.contains("face");
        const std::string first = face(whole_face ? s["face"] : s["between"][0]), second = whole_face ? "" : face(s["between"][1]);
        std::vector<EdgeRef> found = whole_face ? geometry::edges_of(body, first) : geometry::edges_between(body, first, second);
        if (found.empty()) throw Error(whole_face ? "The face \"" + first + "\" has no edges." : "The faces \"" + first + "\" and \"" + second + "\" don't meet along an edge.");
        if (s.contains("near")) {
            double p[3];
            for (std::size_t k = 0; k < 3; ++k) {
                const Json &v = s["near"][k];
                p[k] = to_length(v.is_string() ? evaluate(v.get<std::string>(), lookup_in(values)) : Quantity{v.get<double>(), 0, 0}, "near");
            }
            const auto far = [&](const EdgeRef &e) { return std::hypot(e.position.x - p[0], e.position.y - p[1], e.position.z - p[2]); };
            std::sort(found.begin(), found.end(), [&](const EdgeRef &a, const EdgeRef &b) { return far(a) < far(b); });
            if (found.size() > 1 && far(found[1]) - far(found[0]) < 1e-6) throw Error("Two edges are equally close to \"near\". Give a point closer to one of them.");
            found.resize(1);
        } else if (found.size() > 1 && !whole_face && !s.value("all", false))
            throw Error(std::to_string(found.size()) + " edges lie between \"" + first + "\" and \"" + second + "\". Add \"near\": [x, y, z] to choose one, or \"all\": true.");
        out.insert(out.end(), found.begin(), found.end());
    }
    return {std::move(out), several ? body_name : std::string()};
}

std::map<std::uint32_t, std::string> report_names(const Document &document) {
    std::map<std::uint32_t, std::string> out;
    std::string first;
    for (const Feature &f : document.features) {
        if (f.type == "sketch") {
            out[f.id] = f.name;
            continue;
        }
        if (f.combined) {
            if (first.empty()) first = f.name;
            continue;
        }
        out[f.id] = first.empty() ? f.name : first + " to " + f.name + ", cut together";
        first.clear();
    }
    return out;
}

static std::string asset_name(const Feature &f) { return "assets/" + f.name + (f.asset->mesh ? ".stl" : ".step"); }

Json to_json(const Document &d, bool with_assets) {
    Json parameters = Json::array(), features = Json::array(), assets = Json::object();
    for (const Parameter &p : d.parameters) parameters.push_back({{"name", p.name}, {"value", p.expression}});
    for (const Feature &f : d.features) {
        Json j{{"id", f.id}, {"name", f.name}, {"type", f.type}, {"args", f.args}};
        if (!f.picked.empty()) {
            j["picked"] = Json::array();
            for (const EdgeRef &ref : f.picked) j["picked"].push_back(edge_json(ref));
        }
        if (!f.placed.empty()) j["placed"] = placed_json(f.placed);
        if (f.asset) j["asset"] = asset_name(f);
        if (f.asset && with_assets) assets[asset_name(f)] = to_base64(f.asset->content);
        features.push_back(std::move(j));
    }
    Json out = heading_json("vulcano-part", {d.id, d.part, d.standards});
    out["naming_version"] = 1; // improving the names of faces must not break references in older files
    out["parameters"] = std::move(parameters), out["features"] = std::move(features);
    out["checks"] = Json::array();
    for (const DesignCheck &c : d.checks) out["checks"].push_back({{"name", c.name}, {"args", c.args}});
    out["counters"] = d.counters, out["next_id"] = d.next_id;
    if (!assets.empty()) out["assets"] = std::move(assets);
    return out;
}

// Files can come from anywhere, so everything is checked: names, numbers, types of features and their values. The result has no
// shapes yet.
Document document_from_json(const Json &given, const std::map<std::string, std::string> &files) {
    try {
        const Json json = upgraded(given);
        Heading heading = heading_from_json(json, "vulcano-part");
        if (json.at("naming_version").get<int>() > 1) throw Error("This file was made by a newer version of the program.");
        Document d;
        d.id = std::move(heading.id), d.part = std::move(heading.info), d.standards = std::move(heading.standards);
        std::set<std::string> names;
        std::set<std::uint32_t> ids;
        const auto use_name = [&](const std::string &name) {
            if (!is_valid_name(name) || !names.insert(name).second) throw Error("The name \"" + name + "\" is not allowed, or used twice.");
        };
        for (const Json &p : json.at("parameters")) {
            d.parameters.push_back({p.at("name").get<std::string>(), p.at("value").get<std::string>()});
            use_name(d.parameters.back().name);
        }
        json.at("next_id").get_to(d.next_id);
        json.at("counters").get_to(d.counters);
        for (const Json &j : json.at("features")) {
            Feature f;
            j.at("id").get_to(f.id);
            j.at("name").get_to(f.name);
            j.at("type").get_to(f.type);
            f.args = j.at("args");
            use_name(f.name);
            if (!ids.insert(f.id).second || f.id >= d.next_id) throw Error("The feature \"" + f.name + "\" has an invalid number.");
            const Definition *definition = find_definition(f.type);
            if (!definition || !definition->is_feature) throw Error("The feature \"" + f.name + "\" has the unknown type \"" + f.type + "\".");
            if (!f.args.is_object()) throw Error("The feature \"" + f.name + "\" has no values.");
            validate(*definition, f.args);
            if (j.contains("picked"))
                for (const Json &e : j["picked"]) f.picked.push_back(edge_from_json(e));
            if (j.contains("placed")) f.placed = placed_from_json(j["placed"]);
            if (f.type == "import") {
                const std::string name = j.at("asset").get<std::string>();
                if (const auto file = files.find(name); file != files.end()) f.asset = make_asset(file->second);
                else if (json.contains("assets") && json["assets"].contains(name)) f.asset = make_asset(from_base64(json["assets"][name].get<std::string>()));
                else throw Error("The file lacks \"" + name + "\", the geometry of \"" + f.name + "\".");
            }
            if (f.type == "sketch") arrange_sketch(d, f, f.args["shapes"].size(), false); // checks the names
            d.features.push_back(std::move(f));
        }
        std::set<std::string> check_names;
        for (const Json &j : json.at("checks")) {
            DesignCheck c{j.at("name").get<std::string>(), j.at("args")};
            if (!is_valid_name(c.name) || !check_names.insert(c.name).second) throw Error("The name \"" + c.name + "\" is not allowed, or used twice.");
            validate_check(d, c);
            d.checks.push_back(std::move(c));
        }
        return d;
    } catch (const nlohmann::json::exception &e) {
        throw Error(std::string("The part file is damaged: ") + e.what());
    }
}

// The finished bodies, and what is needed to go on from there. The rest is calculated when an earlier feature changes.
static void add_results(const Document &document, std::vector<std::pair<std::string, std::string>> &entries) {
    std::map<std::string, std::string> keys; // of the last feature of every body
    Json features = Json::object(), frames = Json::object(), bodies = Json::array();
    for (const Feature &f : document.features) {
        if (f.type == "sketch") {
            if (f.sketch && !on_origin_plane(f.args)) frames[f.name] = numbers(f.sketch->frame);
            continue;
        }
        if (!f.target.empty()) keys[f.target] = f.key;
        if (!f.problem.empty() || !f.warnings.empty()) features[f.name] = {{"problem", f.problem}, {"warnings", f.warnings}};
    }
    for (const Body &b : document.bodies()) {
        geometry::Stored stored = geometry::store(b.shape);
        bodies.push_back({{"name", b.name}, {"key", keys.at(b.name)}, {"volume", geometry::measure(b.shape).volume}, {"faces", stored.names}});
        entries.emplace_back(body_file(b.name), std::move(stored.bytes));
    }
    if (bodies.empty()) return;
    const Json state{{"version", kResultVersion}, {"kernel", geometry::kernel_version()}, {"bodies", bodies}, {"features", features}, {"frames", frames}};
    entries.emplace_back(kState, state.dump());
}

// Uses the finished bodies if they belong to exactly this model. Otherwise nothing happens, and everything is calculated.
static void use_results(Document &document, const std::map<std::string, std::string> &files) {
    if (!files.count(kState)) return;
    Document next = document;
    try {
        const Json state = Json::parse(files.at(kState));
        if (state.at("version").get<int>() != kResultVersion || state.at("kernel").get<std::string>() != geometry::kernel_version()) return;
        const std::vector<Step> steps = prepare(next, next.features.size());
        std::map<std::string, std::size_t> last; // the last feature of every body that exists at the end
        const auto result = [&](std::size_t i) { return state.at("features").value(next.features[i].name, Json::object()); };
        for (std::size_t i = 0; i < steps.size(); ++i) {
            if (!steps[i].target.empty()) last[steps[i].target] = i;
            if (result(i).value("problem", "").empty())
                for (const std::string &name : steps[i].used_up) last.erase(name);
        }
        Shapes shapes;
        for (const Json &b : state.at("bodies")) {
            const std::string name = b.at("name").get<std::string>();
            if (!last.count(name) || steps[last.at(name)].key != b.at("key").get<std::string>()) return;
            const geometry::Shape body = geometry::restore({files.at(body_file(name)), b.at("faces").get<std::vector<std::string>>()});
            const double volume = b.at("volume");
            if (!(std::abs(geometry::measure(body).volume - volume) <= 1e-9 * std::abs(volume))) return;
            shapes[name] = body;
        }
        if (shapes.size() != last.size()) return;
        for (std::size_t i = 0; i < steps.size(); ++i) {
            Feature &f = next.features[i];
            if (f.type == "sketch") {
                if (is_free_sketch(f)) continue;
                const auto frame = state.at("frames").find(f.name);
                if (frame == state.at("frames").end()) return; // it had a problem
                const geometry::Frame known = frame_from(*frame);
                solve_sketch(f, steps[i].args, {}, &known);
                f.key = steps[i].key;
                continue;
            }
            if (is_mesh(f)) update_import(f, steps[i].args);
            const bool finished = last.count(steps[i].target) > 0 && last.at(steps[i].target) == i;
            finish(f, steps[i], finished ? shapes.at(steps[i].target) : geometry::Shape(), result(i).value("problem", ""), result(i).value("warnings", std::vector<std::string>()), !finished && !steps[i].target.empty());
        }
    } catch (const std::exception &) {
        return;
    }
    document = std::move(next);
}

void save(const Document &document, const std::filesystem::path &path) {
    perf::Zone zone(perf::Subsystem::Saving);
    std::vector<std::pair<std::string, std::string>> entries{{"model.json", to_json(document).dump(1) + "\n"}};
    for (const Feature &f : document.features)
        if (f.asset) entries.emplace_back(asset_name(f), f.asset->content);
    add_results(document, entries);
    if (std::string picture = thumbnail(document); !picture.empty()) entries.emplace_back("thumbnail.png", std::move(picture));
    write_safely(path, zip(entries), true);
}

Document load(const std::filesystem::path &path) {
    perf::Zone zone(perf::Subsystem::Saving);
    std::map<std::string, std::string> files;
    const Json json = read_model(path, &files);
    Document document = document_from_json(json, files);
    use_results(document, files);
    rebuild(document);
    return document;
}

} // namespace cad
