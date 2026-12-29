// SPDX-License-Identifier: LGPL-2.1-or-later
// Design checks (feature DC-09).
#include "document.hpp"
#include "error.hpp"
#include "inspect.hpp"
#include "perf.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <optional>

namespace cad {
namespace {

struct Kind {
    const char *title; // "The ... is 5 mm"
    const char *unit;
    int length, angle;           // what an expression for the limit must have
    std::size_t least, most;     // how many faces or edges it needs
    bool counts = false;         // whole numbers, compared exactly
};
const std::map<std::string, Kind> &kinds() {
    static const std::map<std::string, Kind> all{
        {"size_x", {"size in x", " mm", 1, 0, 0, 0}},
        {"size_y", {"size in y", " mm", 1, 0, 0, 0}},
        {"size_z", {"size in z", " mm", 1, 0, 0, 0}},
        {"size", {"longest side", " mm", 1, 0, 0, 0}},
        {"volume", {"volume", " mm3", 3, 0, 0, 0}},
        {"area", {"area", " mm2", 2, 0, 0, 1}},
        {"mass", {"mass", " kg", 0, 0, 0, 0}},
        {"bodies", {"number of bodies", "", 0, 0, 0, 0, true}},
        {"solids", {"number of separate pieces", "", 0, 0, 0, 0, true}},
        {"faces", {"number of faces", "", 0, 0, 0, 0, true}},
        {"overlap", {"volume that the bodies have in common", " mm3", 3, 0, 0, 0}},
        {"distance", {"shortest distance", " mm", 1, 0, 2, 2}},
        {"spacing", {"spacing", " mm", 1, 0, 2, 2}},
        {"angle", {"angle", " deg", 0, 1, 2, 2}},
        {"length", {"length", " mm", 1, 0, 1, 1}},
        {"radius", {"radius", " mm", 1, 0, 1, 1}},
        {"diameter", {"diameter", " mm", 1, 0, 1, 1}},
    };
    return all;
}

struct Limits {
    std::optional<double> equals, at_least, at_most, tolerance;
};

std::vector<std::string> targets(const DesignCheck &check) {
    if (!check.args.contains("of")) return {};
    const Json &of = check.args["of"];
    return of.is_string() ? std::vector<std::string>{of.get<std::string>()} : of.get<std::vector<std::string>>();
}

// Fills in the parameters. A plain number is in the unit of the measure, and angles become degrees.
Limits limits(const Document &document, const DesignCheck &check, const Kind &kind) {
    const auto values = parameter_values(document);
    const auto read = [&](const char *key) -> std::optional<double> {
        if (!check.args.contains(key)) return {};
        const Json &v = check.args[key];
        const Quantity q = v.is_string() ? evaluate(v.get_ref<const std::string &>(), lookup_in(values)) : Quantity{v.get<double>(), 0, 0};
        if (!std::isfinite(q.value)) throw Error("\"" + std::string(key) + "\" is not a finite number.");
        if (q.length == 0 && q.angle == 0) return q.value;
        if (q.length != kind.length || q.angle != kind.angle) throw Error("\"" + std::string(key) + "\" has the wrong unit: the " + kind.title + " is measured in" + (*kind.unit ? kind.unit : " plain numbers") + ".");
        return kind.angle ? q.value * 180 / std::numbers::pi : q.value;
    };
    return {read("equals"), read("at_least"), read("at_most"), read("tolerance")};
}

struct Scope {
    std::vector<Body> bodies;
    geometry::Shape shape;
    bool one = false; // the check names a single body
};

// Measures one thing. The errors are only parts of a sentence, because run_checks puts "It could not be measured:" in front.
double measure(const Document &document, const std::string &what, const std::vector<std::string> &of, const Scope &scope) {
    if (what == "bodies") return static_cast<double>(scope.bodies.size());
    if (!scope.shape) throw Error("there is no geometry yet");
    if (what == "overlap") {
        double sum = 0;
        for (std::size_t i = 0; i < scope.bodies.size(); ++i)
            for (std::size_t k = i + 1; k < scope.bodies.size(); ++k) sum += geometry::overlap(scope.bodies[i].shape, scope.bodies[k].shape);
        return sum;
    }
    const auto need = [&](const std::optional<double> &value, const std::string &text) {
        if (!value) throw Error(text);
        return *value;
    };
    if (of.size() == 2) {
        const geometry::Between b = geometry::inspect(scope.shape, of[0], of[1]);
        if (what == "distance") return b.distance;
        if (what == "spacing") return need(b.spacing, "\"" + of[0] + "\" and \"" + of[1] + "\" are not parallel, or have no plane or axis");
        return need(b.angle, "\"" + of[0] + "\" or \"" + of[1] + "\" has no direction") * 180 / std::numbers::pi;
    }
    if (of.size() == 1) {
        const geometry::Item item = geometry::inspect(scope.shape, of[0]);
        const bool edge = of[0].find(" & ") != std::string::npos;
        if (what == "area" && edge) throw Error("\"" + of[0] + "\" is an edge and has no area");
        if (what == "length" && !edge) throw Error("\"" + of[0] + "\" is a face and has no length. Name an edge as \"face & face\"");
        if (what == "area") return item.area;
        if (what == "length") return item.length;
        return need(item.radius, "\"" + of[0] + "\" is a " + item.kind + " and has no radius") * (what == "diameter" ? 2 : 1);
    }
    const geometry::Measures m = geometry::measure(scope.shape);
    const double x = m.high.x - m.low.x, y = m.high.y - m.low.y, z = m.high.z - m.low.z;
    if (what == "size_x") return x;
    if (what == "size_y") return y;
    if (what == "size_z") return z;
    if (what == "size") return std::max({x, y, z});
    if (what == "volume") return m.volume;
    if (what == "area") return m.area;
    if (what == "solids") return m.solids;
    if (what == "faces") return m.faces;
    const auto density = document.part.find("density"); // mass
    if (density == document.part.end()) throw Error("the part has no density. Set it with the command \"part\"");
    return m.volume * 1e-9 * to_number(evaluate(density->second, lookup_in(parameter_values(document))), "density");
}

std::string shown(double value) { // without the last digits, which only come from the calculation
    if (value == 0 || !std::isfinite(value)) return format(value);
    const double step = std::pow(10, std::floor(std::log10(std::abs(value))) - 8);
    const double rounded = std::round(value / std::max(step, 1e-9)) * std::max(step, 1e-9);
    char text[40];
    std::snprintf(text, sizeof text, "%.9g", rounded == 0 ? 0 : rounded);
    return text;
}

} // namespace

void validate_check(const Document &document, const DesignCheck &check) {
    Json args = check.args;
    if (!args.is_object()) throw Error("The design check \"" + check.name + "\" has no values.");
    args["name"] = check.name;
    validate(*find_definition("set_check"), args);
    const std::string what = args["measure"].get<std::string>();
    const Kind &kind = kinds().at(what);
    const std::size_t count = targets(check).size();
    if (count < kind.least || count > kind.most) {
        const std::string wanted = kind.most == 0 ? "no" : kind.most == 2 ? "two" : "one";
        throw Error("\"" + what + "\" needs " + wanted + (wanted == "one" ? " face or edge" : " faces or edges") + " in \"of\", but got " + std::to_string(count) + ".");
    }
    const Limits l = limits(document, check, kind);
    if (!l.equals && !l.at_least && !l.at_most) throw Error("A design check needs \"equals\", \"at_least\" or \"at_most\".");
    if (l.equals && (l.at_least || l.at_most)) throw Error("Use \"equals\" alone, or a range with \"at_least\" and \"at_most\".");
    if (l.tolerance && !l.equals) throw Error("\"tolerance\" only goes with \"equals\".");
    if (l.tolerance && *l.tolerance < 0) throw Error("The tolerance can't be negative.");
    if (l.at_least && l.at_most && *l.at_least > *l.at_most) throw Error("\"at_least\" is larger than \"at_most\", so nothing could pass.");
}

// A check that can't be measured counts as failed, for example because its face is gone. Otherwise a rule could disappear without
// anyone noticing.
std::vector<CheckResult> run_checks(const Document &document) {
    perf::Zone zone(perf::Subsystem::Checking);
    std::vector<CheckResult> out;
    if (document.checks.empty()) return out;
    const Scope all{document.bodies(), document.body()};
    for (const DesignCheck &check : document.checks) {
        CheckResult r;
        r.name = check.name;
        try {
            validate_check(document, check);
            const std::string what = check.args["measure"].get<std::string>(), body = check.args.value("body", "");
            const Kind &kind = kinds().at(what);
            const Limits l = limits(document, check, kind);
            Scope scope = all;
            if (!body.empty()) {
                std::vector<std::string> names;
                for (const Body &b : all.bodies) names.push_back(b.name);
                std::erase_if(scope.bodies, [&](const Body &b) { return b.name != body; });
                if (scope.bodies.empty()) throw Error("there is no body called \"" + body + "\"." + did_you_mean(body, names));
                scope.shape = scope.bodies[0].shape;
            }
            const std::vector<std::string> of = targets(check);
            r.value = measure(document, what, of, scope);
            const double noise = kind.counts ? 0 : 1e-7 + 1e-9 * std::abs(r.value); // the kernel calculates about this exactly
            const bool relative = what == "area" || what == "volume" || what == "mass" || what == "overlap";
            const double tolerance = l.tolerance.value_or(kind.counts ? 0 : relative && l.equals ? 1e-4 * std::abs(*l.equals) : 0.001);
            r.good = (!l.equals || std::abs(r.value - *l.equals) <= tolerance + noise) && (!l.at_least || r.value >= *l.at_least - noise) && (!l.at_most || r.value <= *l.at_most + noise);
            const std::string unit = kind.unit;
            r.text = std::string("The ") + kind.title + (of.empty() ? "" : " of " + listed(of)) + (body.empty() ? "" : " of the body " + body) + " is " + shown(r.value) + unit + ", ";
            const std::string link = r.good ? "as wanted: " : "but should be ";
            if (l.equals) r.text += link + shown(*l.equals) + unit + (tolerance > 0 ? " +/- " + shown(tolerance) + unit : "");
            else if (l.at_least && l.at_most) r.text += link + shown(*l.at_least) + " to " + shown(*l.at_most) + unit;
            else r.text += link + (l.at_least ? "at least " + shown(*l.at_least) : "at most " + shown(*l.at_most)) + unit;
            r.text += ".";
        } catch (const Error &error) {
            r.good = false;
            const std::string reason = error.what();
            r.text = "It could not be measured: " + reason + (reason.ends_with('.') || reason.ends_with('?') ? "" : ".");
        }
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace cad
