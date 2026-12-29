// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Lists all faces or edges, and takes away what doesn't fit one condition after the other. If nothing is left, it says which
// condition removed the last ones. Every edge comes with the text that picks exactly this one in a fillet.
#include "query.hpp"

#include "error.hpp"
#include "inspect.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace cad {
namespace {

struct Entry {
    geometry::Listed what;
    std::string body;
    geometry::Measures box;
    bool alone = true; // no other edge lies between the same faces
};

const std::map<std::string, std::string> &kinds() { // as asked for, and as the geometry calls them
    static const std::map<std::string, std::string> all{{"flat", "flat face"}, {"cylinder", "cylinder"}, {"cone", "cone"}, {"sphere", "sphere"}, {"torus", "torus"},
                                                        {"free_form", "free-form face"}, {"line", "line"}, {"circle", "circle"}, {"ellipse", "ellipse"}, {"curve", "curve"}};
    return all;
}

double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vec(const Json &j) { return {j[0], j[1], j[2]}; }

// "hole1.2/side" and "hole1/side" were made by hole1, "fillet1/round(a/top|a/left)" by fillet1.
bool made_by(const std::string &face, const std::string &feature) {
    const std::string owner = face.substr(0, face.find('/'));
    return owner == feature || owner.starts_with(feature + ".");
}

double size_of(const Entry &e) { return e.what.item.area > 0 ? e.what.item.area : e.what.item.length; }
double tidy(double v) {
    const double r = std::round(v * 1e6) / 1e6;
    return r == 0 ? 0 : r;
}
Json tidy(const Vec3 &v) { return {tidy(v.x), tidy(v.y), tidy(v.z)}; }

// Whether it lies at the very top, left and so on of its body.
bool at_side(const Entry &e, const std::string &side) {
    const bool high = side == "top" || side == "right" || side == "back";
    const auto pick = [&](const Vec3 &v) { return side == "top" || side == "bottom" ? v.z : side == "left" || side == "right" ? v.x : v.y; };
    const double limit = pick(high ? e.box.high : e.box.low);
    if (std::abs(pick(e.what.position) - limit) > 1e-5) return false;
    // The centre of an arc can lie there while the arc does not.
    return e.what.item.kind != "circle" || (e.what.item.direction && std::abs(std::abs(pick(*e.what.item.direction)) - 1) < 1e-6);
}

} // namespace

const Definition &query_definition() {
    using enum ParamType;
    static const Definition all{
        "find_geometry",
        "Finds faces or edges by description. All conditions must be true. For example, the vertical outside edges are {\"what\": \"edges\", \"direction\": \"z\", \"corner\": \"outside\"}, and the rims of all 8 mm holes on top "
        "{\"what\": \"edges\", \"kind\": \"circle\", \"diameter\": 8, \"side\": \"top\"}.",
        false,
        {{"what", Choice, true, "What to look for.", {"faces", "edges"}},
         {"feature", Name, false, "Only what this feature made, such as a hole or pocket. For edges, at least one of the two faces."},
         {"face", Names, false, "Only edges of this face. With two names, only edges between them."},
         {"body", Name, false, "Only in this body."},
         {"kind", Choice, false, "The form. Faces: flat, hole and shaft (cylinders that go all the way round, with the material outside or inside), cylinder (also fillets), cone, sphere, torus, free_form. Edges: line, circle (also arcs), ellipse, curve.", {"flat", "hole", "shaft", "cylinder", "cone", "sphere", "torus", "free_form", "line", "circle", "ellipse", "curve"}},
         {"direction", Direction, false, "Faces that look this way; z is up. With a round \"kind\", those whose axis runs this way or the opposite one. For edges: lines that run this way or the opposite one, and circles with such an axis. \"x\", \"-x\", \"y\", \"-y\", \"z\", \"-z\" or [x, y, z]."},
         {"side", Choice, false, "Only what lies completely at this end of the body: top and bottom (z), left and right (x), front (smallest y) and back (largest y).", {"top", "bottom", "left", "right", "front", "back"}},
         {"corner", Choice, false, "Only edges that point outwards like on a box, inwards like at the floor of a pocket, or that are smooth like beside a fillet.", {"outside", "inside", "smooth"}},
         {"diameter", Length, false, "Only round faces and edges with this diameter."},
         {"radius", Length, false, "Only round faces and edges with this radius."},
         {"near", Point, false, "Sort by the distance from this point, closest first."},
         {"order", Choice, false, "Sort by area or length.", {"largest", "smallest"}},
         {"limit", Number, false, "The most results to return. Default: 40."}}};
    return all;
}

// In this order: checks the names in the query, lists everything, applies one condition after the other ("keep"), sorts, and
// describes what is left. Names are checked first, because a wrong name and "nothing found" need different answers.
Json find_geometry(const Document &document, const Json &given) {
    if (!given.is_object()) throw Error("A query must look like {\"what\": \"edges\", ...}.");
    validate(query_definition(), given);
    const auto values = parameter_values(document);
    const Json q = resolve(query_definition(), given, lookup_in(values));
    const bool faces = q["what"] == "faces";
    if (q.contains("near") && q.contains("order")) throw Error("Sort by \"near\" or by \"order\", not both.");
    if (faces)
        for (const char *key : {"face", "corner"})
            if (q.contains(key)) throw Error("\"" + std::string(key) + "\" only goes with \"what\": \"edges\".");
    const double limit = q.value("limit", 40.0);
    if (!(limit >= 1)) throw Error("\"limit\" must be at least 1.");

    const std::vector<Body> bodies = document.bodies();
    if (bodies.empty()) throw Error("There is no body yet, so there is nothing to find.");
    std::vector<std::string> body_names;
    std::set<std::string> face_names;
    for (const Body &b : bodies) {
        body_names.push_back(b.name);
        for (const std::string &f : geometry::face_names(b.shape)) face_names.insert(f);
    }
    if (q.contains("body") && std::find(body_names.begin(), body_names.end(), q["body"].get<std::string>()) == body_names.end())
        throw Error("There is no body called \"" + q["body"].get<std::string>() + "\"." + did_you_mean(q["body"].get<std::string>(), body_names));
    if (q.contains("feature") && !document.find(q["feature"].get<std::string>()))
        throw Error("There is no feature called \"" + q["feature"].get<std::string>() + "\"." + did_you_mean(q["feature"].get<std::string>(), document.feature_names()));
    for (const Json &f : q.value("face", Json::array()))
        if (!face_names.count(f.get<std::string>())) throw Error("There is no face called \"" + f.get<std::string>() + "\"." + did_you_mean(f.get<std::string>(), {face_names.begin(), face_names.end()}));

    std::vector<Entry> found;
    for (const Body &b : bodies) {
        if (q.contains("body") && q["body"] != b.name) continue;
        const geometry::Measures box = geometry::measure(b.shape);
        std::map<std::vector<std::string>, int> count;
        const auto list = faces ? geometry::list_faces(b.shape) : geometry::list_edges(b.shape);
        for (const geometry::Listed &item : list) ++count[item.faces];
        for (const geometry::Listed &item : list) found.push_back({item, b.name, box, count[item.faces] == 1});
    }
    const std::string all = std::to_string(found.size()) + (faces ? " faces" : " edges");
    std::string hint;
    const auto keep = [&](const char *key, const auto &fits) {
        if (!q.contains(key) || found.empty()) return;
        std::vector<Entry> before = found;
        std::erase_if(found, [&](const Entry &e) { return !fits(e); });
        if (!found.empty()) return;
        hint = "Of " + all + ", " + std::to_string(before.size()) + " were left before \"" + key + "\" was applied, and none after it.";
        std::set<std::string> diameters;
        for (const Entry &e : before)
            if (e.what.item.radius) diameters.insert(format(tidy(2 * *e.what.item.radius)));
        if ((std::string(key) == "diameter" || std::string(key) == "radius") && !diameters.empty()) hint += " They have these diameters: " + listed({diameters.begin(), diameters.end()}, 10) + " mm.";
    };
    const auto has_radius = [&](const Entry &e, double r) { return e.what.item.radius && std::abs(*e.what.item.radius - r) <= 1e-4; };
    keep("feature", [&](const Entry &e) { return std::any_of(e.what.faces.begin(), e.what.faces.end(), [&](const std::string &f) { return made_by(f, q["feature"].get<std::string>()); }); });
    keep("face", [&](const Entry &e) {
        return std::all_of(q["face"].begin(), q["face"].end(), [&](const Json &f) { return std::find(e.what.faces.begin(), e.what.faces.end(), f.get<std::string>()) != e.what.faces.end(); });
    });
    keep("kind", [&](const Entry &e) {
        const std::string kind = q["kind"];
        return kind == "hole" || kind == "shaft" ? e.what.round == kind : e.what.item.kind == kinds().at(kind);
    });
    keep("direction", [&](const Entry &e) {
        const Vec3 wanted = vec(q["direction"]);
        if (!e.what.item.direction || (faces && !q.contains("kind") && e.what.item.kind != "flat face")) return false;
        const double along = dot(wanted, *e.what.item.direction) / std::sqrt(dot(wanted, wanted) * dot(*e.what.item.direction, *e.what.item.direction));
        return (e.what.item.kind == "flat face" ? along : std::abs(along)) > 1 - 1e-9;
    });
    keep("side", [&](const Entry &e) { return at_side(e, q["side"].get<std::string>()); });
    keep("corner", [&](const Entry &e) { return e.what.corner == q["corner"].get<std::string>(); });
    keep("diameter", [&](const Entry &e) { return has_radius(e, q["diameter"].get<double>() / 2); });
    keep("radius", [&](const Entry &e) { return has_radius(e, q["radius"].get<double>()); });
    if (q.contains("near")) {
        const Vec3 p = vec(q["near"]);
        const auto far = [&](const Entry &e) { return std::hypot(e.what.position.x - p.x, e.what.position.y - p.y, e.what.position.z - p.z); };
        std::stable_sort(found.begin(), found.end(), [&](const Entry &a, const Entry &b) { return far(a) < far(b); });
    }
    if (q.contains("order")) {
        const bool large = q["order"] == "largest";
        std::stable_sort(found.begin(), found.end(), [&](const Entry &a, const Entry &b) { return large ? size_of(a) > size_of(b) : size_of(a) < size_of(b); });
    }

    Json out{{"found", found.size()}, {faces ? "faces" : "edges", Json::array()}};
    for (std::size_t i = 0; i < found.size() && static_cast<double>(i) < limit; ++i) {
        const Entry &e = found[i];
        const geometry::Item &item = e.what.item;
        Json j{{"name", faces ? e.what.faces[0] : e.what.faces[0] + " & " + e.what.faces[1]}, {"kind", e.what.round.empty() ? item.kind : e.what.round}};
        if (bodies.size() > 1) j["body"] = e.body;
        if (item.pieces > 1) j["pieces"] = item.pieces;
        if (faces) j["area_mm2"] = tidy(item.area);
        else j["length_mm"] = tidy(item.length), j["corner"] = e.what.corner;
        if (item.radius) j["diameter_mm"] = tidy(2 * *item.radius);
        if (item.direction) j["direction"] = tidy(*item.direction);
        j["position_mm"] = tidy(e.what.position);
        if (!faces) {
            j["pick"] = {{"between", e.what.faces}};
            if (!e.alone) j["pick"]["near"] = tidy(e.what.position);
        }
        out[faces ? "faces" : "edges"].push_back(std::move(j));
    }
    if (static_cast<double>(found.size()) > limit) out["hint"] = "Only the first " + format(std::floor(limit)) + " are shown. Add conditions, or raise \"limit\".";
    if (!hint.empty()) out["hint"] = hint;
    return out;
}

} // namespace cad
