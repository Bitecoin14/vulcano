// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The JSON that describes a part, for "vulcano check --json", for AI programs and for the status line of the window. Names of
// values end in their unit, such as "volume_mm3".
#include "describe.hpp"

#include "inspect.hpp"

#include <cmath>
#include <numbers>

namespace cad {
namespace {

double degrees(double radians) { return radians * 180 / std::numbers::pi; }

Json quantity_json(const Quantity &q) {
    if (q.length == 0 && q.angle == 1) return {{"result", degrees(q.value)}, {"unit", "deg"}};
    if (q.length == 0 && q.angle == 0) return {{"result", q.value}};
    if (q.angle == 0 && q.length > 0) return {{"result", q.value}, {"unit", q.length == 1 ? "mm" : "mm" + std::to_string(q.length)}};
    return {{"result", q.value}, {"unit", "mm^" + std::to_string(q.length) + " rad^" + std::to_string(q.angle)}};
}

Json sketch_json(const Feature &f) {
    const sketch::Solution &s = f.sketch->solution;
    const bool closed = f.sketch->open.empty();
    Json shapes = Json::object();
    for (const sketch::Shape &shape : s.shapes) shapes[shape.name] = shape.at;
    Json out{{"name", f.name}, {"freedom", s.freedom}, {"loose", s.loose}, {"closed", closed}, {"outlines", f.sketch->profile.regions.size()}, {"area_mm2", sketch::measure(f.sketch->profile).area}, {"shapes", shapes}};
    if (!closed) out["open"] = f.sketch->open;
    return out;
}

} // namespace

Json point_json(const Vec3 &v) { return {v.x, v.y, v.z}; }

std::string short_text(double value) {
    const double rounded = std::round(value * 1e6) / 1e6;
    return format(rounded == 0 ? 0 : rounded);
}

// What was entered, not what it became: check_model measures the result.
Json describe_model(const Document &document) {
    Json out{{"part", document.part}, {"parameters", Json::array()}, {"features", Json::array()}, {"bodies", Json::array()}, {"design_checks", Json::array()}};
    const auto values = parameter_values(document);
    for (const Parameter &p : document.parameters) {
        Json j{{"name", p.name}, {"value", p.expression}};
        j.update(quantity_json(values.at(p.name)));
        out["parameters"].push_back(std::move(j));
    }
    for (const Feature &f : document.features) {
        Json j{{"name", f.name}, {"type", f.type}, {"args", f.args}, {"works", f.problem.empty()}};
        if (!f.target.empty()) j["changes_body"] = f.target;
        if (!f.problem.empty()) j["problem"] = f.problem;
        if (!f.warnings.empty()) j["warnings"] = f.warnings;
        if (f.sketch) j["sketch"] = sketch_json(f), j["sketch"].erase("name");
        out["features"].push_back(std::move(j));
    }
    for (const Body &b : document.bodies()) {
        const geometry::Measures m = geometry::measure(b.shape);
        out["bodies"].push_back({{"name", b.name}, {"low_mm", point_json(m.low)}, {"high_mm", point_json(m.high)}, {"volume_mm3", m.volume}, {"faces", geometry::face_names(b.shape)}});
    }
    for (const DesignCheck &c : document.checks) {
        Json j{{"name", c.name}};
        j.update(c.args);
        out["design_checks"].push_back(std::move(j));
    }
    return out;
}

// Collects problems from three places: features that don't work, faults in the geometry, and design checks that are not met.
ModelReport check_model(const Document &document, std::vector<std::string> notes) {
    ModelReport report;
    Json problems = Json::array(), meshes = Json::array(), sketches = Json::array(), body_list = Json::array(), checks = Json::array();
    for (const Feature &f : document.features) {
        if (!f.problem.empty()) problems.push_back(f.name + ": " + f.problem);
        if (f.sketch) sketches.push_back(sketch_json(f));
        if (!f.imported || !f.imported->mesh) continue;
        const geometry::MeshMeasures m = geometry::measure(*f.imported->mesh);
        meshes.push_back({{"name", f.name}, {"triangles", f.imported->mesh->triangles.size()}, {"closed", m.open == 0}, {"pieces", m.pieces}, {"volume_mm3", m.volume}, {"area_mm2", m.area}, {"low_mm", point_json(m.low)}, {"high_mm", point_json(m.high)}});
    }
    std::vector<Body> bodies = document.bodies();
    const bool several = bodies.size() > 1;
    if (bodies.empty() && meshes.empty()) bodies.emplace_back(); // the check says that there is nothing. A part can consist of a mesh only
    for (const Body &b : bodies) {
        for (const geometry::Issue &issue : geometry::check(b.shape)) {
            const std::string line = (several ? b.name + ": " : "") + issue.text;
            if (issue.error) problems.push_back(line);
            else notes.push_back(line);
        }
        if (!b.shape) continue;
        const geometry::Measures m = geometry::measure(b.shape);
        body_list.push_back({{"name", b.name}, {"volume_mm3", m.volume}, {"faces", m.faces}, {"solids", m.solids}, {"low_mm", point_json(m.low)}, {"high_mm", point_json(m.high)}});
    }
    for (const CheckResult &c : run_checks(document)) {
        checks.push_back({{"name", c.name}, {"passed", c.good}, {"value", c.value}, {"text", c.text}});
        report.as_wanted = report.as_wanted && c.good;
    }
    report.sound = problems.empty();
    report.json = {{"ok", report.sound && report.as_wanted}, {"problems", problems}, {"notes", notes}, {"features", document.feature_names()}};
    if (!sketches.empty()) report.json["sketches"] = sketches;
    if (!meshes.empty()) report.json["meshes"] = meshes;
    report.json["bodies"] = body_list;
    if (const geometry::Shape body = document.body()) {
        const geometry::Measures m = geometry::measure(body);
        report.json["measures"] = {{"volume_mm3", m.volume}, {"area_mm2", m.area}, {"centre_mm", point_json(m.centre)}, {"low_mm", point_json(m.low)}, {"high_mm", point_json(m.high)}, {"solids", m.solids}, {"faces", m.faces}, {"edges", m.edges}};
        if (const auto density = document.part.find("density"); density != document.part.end())
            report.json["measures"]["mass_kg"] = m.volume * 1e-9 * to_number(evaluate(density->second, lookup_in(parameter_values(document))), "density");
    }
    if (!checks.empty()) report.json["design_checks"] = checks;
    return report;
}

Json measure_items(const geometry::Shape &shape, const std::vector<std::string> &names) {
    Json out = Json::object(), items = Json::array();
    for (const std::string &name : names) {
        const geometry::Item item = geometry::inspect(shape, name);
        Json j{{"what", name}, {"kind", item.kind}, {"pieces", item.pieces}};
        if (item.area > 0) j["area_mm2"] = item.area;
        if (item.length > 0) j["length_mm"] = item.length;
        if (item.radius) j["radius_mm"] = *item.radius;
        if (item.direction) j["direction"] = point_json(*item.direction);
        if (item.position) j["position_mm"] = point_json(*item.position);
        items.push_back(j);
    }
    out["items"] = items;
    if (names.size() != 2) return out;
    const geometry::Between b = geometry::inspect(shape, names[0], names[1]);
    out["distance_mm"] = b.distance, out["from_mm"] = point_json(b.from), out["to_mm"] = point_json(b.to);
    if (b.angle) out["angle_deg"] = degrees(*b.angle);
    if (b.spacing) out["spacing_mm"] = *b.spacing;
    return out;
}

} // namespace cad
