// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Translates between the JSON of a sketch and src/sketch: planes, shapes, constraints, and the names of new ones. Then turns solved
// sketches into solids.
#include "sketches.hpp"

#include "error.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace cad {
namespace {

using sketch::Kind;
using sketch::Point2;

Point2 point2(const Json &v) { return {v[0].get<double>(), v[1].get<double>()}; }

sketch::Rule rule_of(const std::string &name) {
    static const std::vector<std::string> names{"coincident", "horizontal", "vertical", "parallel", "perpendicular", "tangent", "equal", "concentric", "symmetric", "midpoint", "fixed",
                                                "distance", "distance_x", "distance_y", "angle", "radius", "diameter"}; // in the order of sketch::Rule
    const auto it = std::find(names.begin(), names.end(), name);
    if (it == names.end()) throw Error("Unknown constraint \"" + name + "\".");
    return static_cast<sketch::Rule>(it - names.begin());
}

sketch::Drawing to_drawing(const Json &args) {
    sketch::Drawing out;
    for (const Json &s : args.at("shapes")) {
        const std::string kind = s.at("shape"), name = s.value("name", "");
        const bool construction = s.value("construction", false);
        if (kind == "rectangle") {
            if (s.contains("corner") && s.contains("centre")) throw Error(name + ": give the corner or the centre, not both.");
            const Point2 size = point2(s["size"]);
            Point2 corner = s.contains("corner") ? point2(s["corner"]) : Point2{};
            if (s.contains("centre")) corner = {point2(s["centre"]).x - size.x / 2, point2(s["centre"]).y - size.y / 2};
            sketch::add_rectangle(out, name, corner, size, s.contains("centre"), construction);
            continue;
        }
        sketch::Shape shape{name, Kind::Point, {}, construction || kind == "point", s.value("clockwise", false)};
        const auto add = [&](const char *value) { shape.at.push_back(s[value][0]), shape.at.push_back(s[value][1]); };
        if (kind == "line") shape.kind = Kind::Line, add("from"), add("to");
        else if (kind == "circle") shape.kind = Kind::Circle, add("centre"), shape.at.push_back(s["diameter"].get<double>() / 2);
        else if (kind == "arc") shape.kind = Kind::Arc, add("centre"), add("from"), add("to"), shape.at.push_back(std::hypot(shape.at[2] - shape.at[0], shape.at[3] - shape.at[1]));
        else add("at");
        out.shapes.push_back(std::move(shape));
    }
    if (args.contains("constraints"))
        for (const Json &c : args["constraints"]) out.constraints.push_back({c.value("name", ""), rule_of(c.at("constraint")), c.at("of").get<std::vector<std::string>>(), c.value("value", 0.0)});
    return out;
}

// The names a shape brings along: a rectangle consists of several lines.
std::vector<std::string> names_in(const Json &shape) {
    const std::string name = shape.at("name");
    if (shape.at("shape") != "rectangle") return {name};
    auto names = sketch::rectangle_parts(name);
    if (!shape.contains("centre")) names.pop_back();
    names.push_back(name);
    return names;
}

geometry::Frame frame_on_body(const std::string &plane, const std::vector<Body> &bodies) {
    std::vector<geometry::Shape> shapes, with;
    std::vector<std::string> names;
    for (const Body &b : bodies) {
        if (!b.shape) continue;
        shapes.push_back(b.shape);
        const auto faces = geometry::face_names(b.shape);
        if (std::find(faces.begin(), faces.end(), plane) != faces.end()) with.push_back(b.shape), names.push_back(b.name);
    }
    if (shapes.empty()) throw Error("The plane must be \"xy\", \"xz\" or \"yz\", because there is no body with a face called \"" + plane + "\" yet.");
    if (with.size() > 1) throw Error("The face \"" + plane + "\" exists in several bodies: " + listed(names) + ". Add \"body\" to choose one.");
    return geometry::face_frame(with.empty() ? geometry::together(shapes) : with[0], plane); // explains what is wrong if there is none
}

geometry::Frame frame_for(const Json &args, const std::vector<Body> &bodies) {
    const std::string plane = args.value("plane", "xy");
    geometry::Frame frame;
    if (plane == "xy") frame = geometry::frame_on({}, {0, 0, 1});
    else if (plane == "xz") frame = geometry::frame_on({}, {0, -1, 0});
    else if (plane == "yz") frame = geometry::frame_on({}, {1, 0, 0});
    else frame = frame_on_body(plane, bodies);
    const double offset = args.value("offset", 0.0);
    if (!(std::abs(offset) <= 1e6)) throw Error("The offset can be 1,000,000 mm at most.");
    frame.origin.x += offset * frame.normal.x, frame.origin.y += offset * frame.normal.y, frame.origin.z += offset * frame.normal.z;
    return frame;
}

} // namespace

bool on_origin_plane(const Json &args) {
    const Json plane = args.value("plane", Json("xy"));
    return plane == "xy" || plane == "xz" || plane == "yz";
}

void solve_sketch(Feature &feature, const Json &args, const std::vector<Body> &bodies, const geometry::Frame *known_frame) {
    const auto result = std::make_shared<SketchResult>();
    result->frame = known_frame ? *known_frame : frame_for(args, bodies);
    result->solution = sketch::solve(to_drawing(args), feature.placed);
    try {
        result->profile = sketch::find_profile(result->solution.shapes);
    } catch (const Error &error) {
        result->open = error.what(); // fine while drawing; extrude and revolve report it
    }
    feature.placed = result->solution.memory;
    feature.warnings.clear();
    for (const std::string &name : result->solution.repeated) feature.warnings.push_back(name + " says nothing new, because other constraints already settle it.");
    feature.sketch = result;
}

// Works out from where to where the outline is moved or turned. "ahead" is the distance along the normal of the sketch, "back" the
// one against it. A cut in a sketch on a face goes against the normal, because that points out of the body.
geometry::Shape sweep_sketch(const Document &document, const Feature &feature, const Json &args, const geometry::Shape &body) {
    const std::string wanted = args.at("sketch");
    const Feature *drawn = nullptr;
    std::vector<std::string> sketches;
    for (const Feature &f : document.features) { // only what comes before
        if (&f == &feature) break;
        if (f.type != "sketch") continue;
        sketches.push_back(f.name);
        if (f.name == wanted) drawn = &f;
    }
    if (!drawn) throw Error("There is no sketch called \"" + wanted + "\" before " + feature.name + "." + did_you_mean(wanted, sketches));
    if (!drawn->sketch) throw Error(drawn->name + " does not work: " + drawn->problem);
    const SketchResult &from = *drawn->sketch;
    if (!from.open.empty()) throw Error(drawn->name + ": " + from.open);
    const std::string operation = args.value("operation", "join");
    const bool adds = operation == "join" || operation == "new";
    const bool symmetric = args.value("symmetric", false);
    bool reverse = args.value("reverse", false);

    if (feature.type == "revolve") {
        const std::string axis = args.at("axis");
        Point2 point, direction{1, 0};
        if (axis == "y_axis") direction = {0, 1};
        else if (axis != "x_axis") {
            std::vector<std::string> lines{"x_axis", "y_axis"};
            const sketch::Shape *found = nullptr;
            for (const sketch::Shape &s : from.solution.shapes) {
                if (s.kind != Kind::Line) continue;
                lines.push_back(s.name);
                if (s.name == axis) found = &s;
            }
            if (!found) throw Error("There is no line called \"" + axis + "\" in " + drawn->name + "." + did_you_mean(axis, lines));
            point = found->point(0), direction = {found->point(1).x - point.x, found->point(1).y - point.y};
        }
        const double angle = args.value("angle", 2 * std::numbers::pi), sign = reverse ? -1 : 1;
        return geometry::revolve(from.frame, from.profile, point, direction, symmetric ? -sign * angle / 2 : 0, symmetric ? sign * angle / 2 : sign * angle, feature.name, drawn->name);
    }

    if (!adds && !on_origin_plane(drawn->args)) reverse = !reverse; // into the body
    const double sign = reverse ? -1 : 1;
    double back = 0, ahead = 0;
    if (args.value("through", false)) {
        if (args.contains("distance") || args.contains("second_distance")) throw Error("Give a distance or \"through\", not both.");
        if (adds) throw Error("\"through\" only works with \"operation\": \"cut\" or \"intersect\".");
        const auto [low, high] = geometry::extent(body, from.frame.origin, from.frame.normal);
        ahead = std::max(0.0, reverse ? -low : high) + 1;
        if (symmetric) back = std::max(0.0, reverse ? high : -low) + 1;
    } else {
        if (!args.contains("distance")) throw Error("\"extrude\" needs \"distance\", or \"through\": true for a cut.");
        ahead = args["distance"];
        if (!(ahead > 1e-4)) throw Error("The distance must be greater than 0.0001 mm, but is " + format(ahead) + " mm. Use \"reverse\" for the other direction.");
        if (args.contains("second_distance")) {
            if (symmetric) throw Error("Use \"symmetric\" or \"second_distance\", not both.");
            back = args["second_distance"];
            if (!(back > 0)) throw Error("The second distance must be greater than 0, but is " + format(back) + " mm.");
        }
        if (symmetric) back = ahead /= 2;
    }
    return geometry::extrude(from.frame, from.profile, -sign * back, sign * ahead, feature.name, drawn->name);
}

// Everything in a sketch needs a name, so that constraints, messages and later changes can refer to it. Ends drawn in the same
// place become joined with a constraint like any other, which the user can see and delete.
void arrange_sketch(Document &document, Feature &feature, std::size_t first_new, bool join) {
    if (!feature.args.contains("constraints")) feature.args["constraints"] = Json::array(); // first, because it moves the others
    Json &shapes = feature.args["shapes"], &constraints = feature.args["constraints"];

    std::set<std::string> used{"origin", "x_axis", "y_axis"};
    const auto take = [&](const std::string &name) {
        if (!used.insert(name).second) throw Error("The name \"" + name + "\" is used twice in " + feature.name + ".");
    };
    for (const Json &s : shapes)
        if (s.contains("name"))
            for (const std::string &name : names_in(s)) take(name);
    for (const Json &c : constraints)
        if (c.contains("name")) take(c["name"].get<std::string>());
    const auto new_name = [&](const std::string &type) {
        for (;;) {
            const std::string name = type + std::to_string(++document.counters[feature.name + "/" + type]);
            if (!used.count(name)) return name;
        }
    };
    const auto name_all = [&](Json &list, const char *key) {
        for (Json &item : list) {
            if (item.contains("name")) continue;
            item["name"] = new_name(item[key].get<std::string>());
            if (key == std::string("shape"))
                for (const std::string &name : names_in(item)) take(name);
            else take(item["name"].get<std::string>());
        }
    };
    name_all(shapes, "shape");
    for (Json &c : constraints)
        if (c["of"].is_string()) c["of"] = Json::array({c["of"]});
    name_all(constraints, "constraint");
    if (!join || first_new >= shapes.size()) return;

    const auto values = parameter_values(document);
    const Json resolved = resolve(*find_definition("sketch"), feature.args, lookup_in(values));
    Json before = resolved; // a rectangle consists of several shapes, so count the old ones
    before["shapes"].erase(before["shapes"].begin() + static_cast<std::ptrdiff_t>(first_new), before["shapes"].end());
    before["constraints"] = Json::array();
    for (const auto &[a, b] : sketch::missing_joins(to_drawing(resolved), feature.placed, to_drawing(before).shapes.size()))
        constraints.push_back({{"constraint", "coincident"}, {"of", {a, b}}, {"name", new_name("coincident")}});
}

Json &sketch_item(Feature &feature, const std::string &name) {
    std::vector<std::string> names;
    for (const char *list : {"shapes", "constraints"})
        for (Json &item : feature.args[list]) {
            if (item["name"] == name) return item;
            names.push_back(item["name"].get<std::string>());
            if (item.value("shape", "") == "rectangle")
                for (const std::string &part : names_in(item))
                    if (part == name) throw Error("\"" + name + "\" is part of the rectangle \"" + names.back() + "\". Use that name.");
        }
    throw Error("There is nothing called \"" + name + "\" in " + feature.name + "." + did_you_mean(name, names));
}

std::vector<std::string> remove_items(Feature &feature, const std::vector<std::string> &names) {
    std::set<std::string> gone; // everything a constraint could refer to
    for (const std::string &name : names) {
        const Json &item = sketch_item(feature, name);
        if (item.contains("shape"))
            for (const std::string &part : names_in(item)) gone.insert(part);
    }
    const auto wanted = [&](const Json &item) { return std::find(names.begin(), names.end(), item["name"].get<std::string>()) != names.end(); };
    std::vector<std::string> also;
    for (const char *list : {"shapes", "constraints"}) {
        Json left = Json::array();
        for (const Json &item : feature.args[list]) {
            if (wanted(item)) continue;
            const bool lost = item.contains("of") && std::any_of(item["of"].begin(), item["of"].end(), [&](const Json &ref) {
                const std::string text = ref;
                return gone.count(text.substr(0, text.find('.'))) > 0;
            });
            if (!lost) left.push_back(item);
            else if (item["constraint"] != "coincident") also.push_back(item["name"]); // joints are not worth mentioning
        }
        feature.args[list] = std::move(left);
    }
    for (const std::string &name : gone) feature.placed.erase(name);
    return also;
}

Json placed_json(const sketch::Memory &memory) {
    Json out = Json::object();
    for (const auto &[name, placed] : memory) out[name] = {{"drawn", placed.drawn}, {"now", placed.now}};
    return out;
}

sketch::Memory placed_from_json(const Json &json) {
    sketch::Memory out;
    for (const auto &[name, placed] : json.items()) out[name] = {placed.at("drawn").get<std::vector<double>>(), placed.at("now").get<std::vector<double>>()};
    return out;
}

} // namespace cad
