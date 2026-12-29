// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The table of all commands, followed by the functions that work with it. The help texts are read by people in the window and by AI
// programs, so they must make sense without the code.
#include "definitions.hpp"

#include "error.hpp"

#include <algorithm>
#include <cmath>

namespace cad {
namespace {

using enum ParamType;

const Param kName{"name", Name, false, "Name of the new feature. Chosen automatically if left out."};
const Param kOperation{"operation", Choice, false, "What to do with the body so far. \"new\" starts a separate body, named after this feature. Default: join.", {"join", "cut", "intersect", "new"}};
const Param kBody{"body", Name, false, "Name of the body that changes. Only needed if there are several."};
const Param kEdges{"edges", Edges, true,
                   "List of edges. Each is {\"between\": [face, face]} or {\"face\": face} for all edges of a face. If several edges lie between the same faces, add "
                   "\"near\": [x, y, z] to take the closest one, or \"all\": true."};

[[noreturn]] void wrong(const Definition &d, const Param &p, const std::string &wanted) {
    throw Error(quoted(p.name) + " in " + quoted(d.name) + " must be " + wanted + ".");
}

bool is_value(const Json &v) { return v.is_number() || v.is_string(); }
bool is_point(const Json &v) { return v.is_array() && v.size() == 3 && std::all_of(v.begin(), v.end(), is_value); }

// The definition of one shape or constraint, such as {"shape": "line", ...}.
const Definition &item_definition(const std::vector<Definition> &all, const char *key, const Json &item) {
    if (!item.is_object() || !item.contains(key) || !item[key].is_string()) throw Error(std::string("Each ") + key + " must look like {\"" + key + "\": " + quoted(all[0].name) + ", ...}.");
    const std::string name = item[key].get<std::string>();
    std::vector<std::string> names;
    for (const Definition &d : all) {
        if (d.name == name) return d;
        names.push_back(d.name);
    }
    throw Error(std::string("There is no ") + key + " called " + quoted(name) + "." + did_you_mean(name, names) + " Possible are: " + listed(names, 30) + ".");
}
Json without(Json item, const char *key) {
    item.erase(key);
    return item;
}

Json axis(const std::string &text) {
    const bool minus = text.starts_with('-');
    const std::string letter = text.substr(minus || text.starts_with('+') ? 1 : 0);
    const double s = minus ? -1 : 1;
    if (letter == "x") return {s, 0.0, 0.0};
    if (letter == "y") return {0.0, s, 0.0};
    if (letter == "z") return {0.0, 0.0, s};
    return nullptr;
}

// One case for each type of value. Each message shows an example of what would be right, because AI programs learn from it too.
void check_value(const Definition &d, const Param &p, const Json &v) {
    switch (p.type) {
    case Length:
        if (!is_value(v)) wrong(d, p, "a length, such as 20, \"2 cm\" or \"height / 2\"");
        break;
    case Angle:
        if (!is_value(v)) wrong(d, p, "an angle, such as 30 or \"30 deg\"");
        break;
    case Number:
        if (!is_value(v)) wrong(d, p, "a number or an expression");
        break;
    case Value:
        if (!is_value(v)) wrong(d, p, "a number or an expression with units, such as \"20 mm\"");
        break;
    case Text:
        if (!v.is_string() || v.get_ref<const std::string &>().size() > 1000) wrong(d, p, "a text of at most 1000 characters");
        break;
    case Name:
        if (!v.is_string() || !is_valid_name(v.get_ref<const std::string &>())) wrong(d, p, "a name made of letters, digits and \"_\" that is not a unit or function");
        break;
    case Flag:
        if (!v.is_boolean()) wrong(d, p, "true or false");
        break;
    case Choice:
        if (!v.is_string() || std::find(p.choices.begin(), p.choices.end(), v.get<std::string>()) == p.choices.end()) {
            std::string list;
            for (const std::string &c : p.choices) list += (list.empty() ? "" : ", ") + quoted(c);
            wrong(d, p, "one of " + list);
        }
        break;
    case Direction:
        if (!is_point(v) && !(v.is_string() && !axis(v.get<std::string>()).is_null())) wrong(d, p, "\"x\", \"-x\", \"y\", \"-y\", \"z\", \"-z\" or [x, y, z]");
        break;
    case Point:
        if (!is_point(v)) wrong(d, p, "a point [x, y, z]");
        break;
    case Points:
        if (!is_point(v) && !(v.is_array() && !v.empty() && v.size() <= 10000 && std::all_of(v.begin(), v.end(), is_point))) wrong(d, p, "a point [x, y, z] or a list of points");
        break;
    case Edges: {
        const char *wanted = "a list such as [{\"between\": [\"box1/top\", \"box1/right\"]}]";
        if (!v.is_array() || v.empty()) wrong(d, p, wanted);
        for (const Json &e : v) {
            if (!e.is_object()) wrong(d, p, wanted);
            const bool between = e.contains("between"), face = e.contains("face");
            if (between == face) wrong(d, p, wanted);
            if (face && !e["face"].is_string()) wrong(d, p, wanted);
            if (between && !(e["between"].is_array() && e["between"].size() == 2 && e["between"][0].is_string() && e["between"][1].is_string())) wrong(d, p, wanted);
            for (const auto &[key, value] : e.items()) {
                if (key == "near" ? !is_point(value) : key == "all" ? !value.is_boolean() : key != "between" && key != "face") wrong(d, p, wanted);
            }
        }
        break;
    }
    case Content:
        if (!v.is_string()) wrong(d, p, "a text in Base64");
        break;
    case Object:
        if (!v.is_object()) wrong(d, p, "an object, such as {\"radius\": 5}");
        break;
    case Commands:
        if (!v.is_array() || v.empty() || !std::all_of(v.begin(), v.end(), [](const Json &c) { return c.is_object() && c.contains("cmd") && c["cmd"].is_string(); }))
            wrong(d, p, "a list of commands, such as [{\"cmd\": \"box\", \"size\": [40, 30, 10]}]");
        break;
    case Point2:
        if (!v.is_array() || v.size() != 2 || !std::all_of(v.begin(), v.end(), is_value)) wrong(d, p, "[x, y] in the sketch");
        break;
    case Names: {
        const auto is_text = [](const Json &t) { return t.is_string() && !t.get_ref<const std::string &>().empty() && t.get_ref<const std::string &>().size() <= 200; };
        if (!is_text(v) && !(v.is_array() && !v.empty() && std::all_of(v.begin(), v.end(), is_text))) wrong(d, p, "a name or a list of names");
        break;
    }
    case Shapes:
    case Constraints: {
        const char *key = p.type == Shapes ? "shape" : "constraint";
        if (!v.is_array()) wrong(d, p, std::string("a list, such as [{\"") + key + "\": ...}]");
        for (const Json &item : v) validate(item_definition(p.type == Shapes ? shape_definitions() : constraint_definitions(), key, item), without(item, key));
        break;
    }
    }
}

} // namespace

const std::vector<Definition> &definitions() {
    static const std::vector<Definition> all{
        {"box", "Adds a box.", true,
         {{"size", Point, true, "Lengths in x, y and z."}, {"corner", Point, false, "Corner with the smallest x, y and z. Default: [0, 0, 0]."}, kOperation, kBody, kName}},
        {"cylinder", "Adds a cylinder.", true,
         {{"diameter", Length, true, "Diameter."},
          {"height", Length, true, "Height."},
          {"centre", Point, false, "Centre of the bottom face. Default: [0, 0, 0]."},
          {"direction", Direction, false, "From bottom to top. Default: \"z\"."},
          kOperation, kBody,
          kName}},
        {"cone", "Adds a cone, or a part of one.", true,
         {{"diameter", Length, true, "Diameter at the bottom."},
          {"top_diameter", Length, false, "Diameter at the top. Default: 0, a sharp tip."},
          {"height", Length, true, "Height."},
          {"centre", Point, false, "Centre of the bottom face. Default: [0, 0, 0]."},
          {"direction", Direction, false, "From bottom to top. Default: \"z\"."},
          kOperation, kBody,
          kName}},
        {"torus", "Adds a ring with a round section.", true,
         {{"diameter", Length, true, "Diameter of the circle in the middle of the tube."},
          {"thickness", Length, true, "Diameter of the tube."},
          {"centre", Point, false, "Centre. Default: [0, 0, 0]."},
          {"direction", Direction, false, "Axis. Default: \"z\"."},
          kOperation, kBody,
          kName}},
        {"sphere", "Adds a sphere.", true, {{"diameter", Length, true, "Diameter."}, {"centre", Point, false, "Centre. Default: [0, 0, 0]."}, kOperation, kBody, kName}},
        {"hole", "Drills one or more equal holes with a flat bottom.", true,
         {{"diameter", Length, true, "Diameter."},
          {"at", Points, true, "Centre of the hole where the drill enters, or a list of centres."},
          {"depth", Length, false, "Depth. Leave out to drill through the whole body."},
          {"direction", Direction, false, "Drilling direction. Default: \"-z\"."},
          kBody,
          kName}},
        {"sketch",
         "Draws flat shapes on a plane, for extrude and revolve. Shapes start where they are drawn; constraints then move them. Without constraints they stay exactly there. Points drawn in the same place are joined, "
         "and so are points drawn at the origin.",
         true,
         {{"plane", Text, false,
           "\"xy\" (default), \"xz\" (seen from the front, y up), \"yz\" (seen from the right, y up), or a flat face such as \"box1/top\". On a face, the origin is the point closest to the global origin; y "
           "points up, and on level faces x points along the global x axis."},
          {"offset", Length, false, "Distance from the plane, along its normal. Can be negative."},
          {"body", Name, false, "The body with that face. Only needed if several have one with this name."},
          {"shapes", Shapes, true, "The shapes."},
          {"constraints", Constraints, false, "The constraints."},
          {"join", Flag, false, "Whether to join points that are drawn in the same place. Default: true."},
          kName}},
        {"extrude", "Makes a solid by pushing the outline of a sketch. Outlines inside others become holes.", true,
         {{"sketch", Name, true, "Name of the sketch."},
          {"distance", Length, false, "How far. Needed unless \"through\" is true."},
          {"second_distance", Length, false, "How far to the other side of the sketch as well."},
          {"symmetric", Flag, false, "Half of the distance to each side."},
          {"through", Flag, false, "Through the whole body; only for cut and intersect. With \"symmetric\", to both sides."},
          {"reverse", Flag, false, "The other way. Without it, the direction is the normal of the sketch: up from \"xy\", to the front from \"xz\", to the right from \"yz\", and out of the body from a face. A cut or intersect from a face goes into the body."},
          kOperation, kBody,
          kName}},
        {"revolve", "Makes a solid by turning the outline of a sketch around an axis.", true,
         {{"sketch", Name, true, "Name of the sketch."},
          {"axis", Text, true, "\"x_axis\" or \"y_axis\" of the sketch, or the name of a line in it. The outline must stay on one side."},
          {"angle", Angle, false, "Default: a full turn."},
          {"symmetric", Flag, false, "Half of the angle to each side."},
          {"reverse", Flag, false, "Turns the other way. Without it, the turn is counter-clockwise when looking against the axis."},
          kOperation, kBody,
          kName}},
        {"import", "Reads a STEP or STL file. The part keeps its own copy, so the file is not needed afterwards.", true,
         {{"file", Text, true, "The file. For \"content\", only its name."},
          {"content", Content, false, "The content of the file as Base64, instead of reading it from disk."},
          {"unit", Choice, false, "Length of one unit in an STL file, which doesn't say so itself. Default: mm.", {"mm", "cm", "m", "in"}},
          kOperation, kBody,
          kName}},
        {"draw", "Adds shapes and constraints to a sketch.", false,
         {{"sketch", Name, true, "Name of the sketch."},
          {"shapes", Shapes, false, "The new shapes."},
          {"constraints", Constraints, false, "The new constraints."},
          {"join", Flag, false, "Whether to join new points to points in the same place. Default: true."}}},
        {"fillet", "Rounds edges.", true, {{"radius", Length, true, "Radius."}, kEdges, kBody, kName}},
        {"chamfer", "Bevels edges.", true,
         {{"distance", Length, true, "Width on each face, or only on \"side\" if there is a second distance or an angle."},
          {"second_distance", Length, false, "Width on the other face."},
          {"angle", Angle, false, "Angle between the bevel and \"side\", instead of a second distance."},
          {"side", Text, false, "Name of the face on which \"distance\" is measured. Needed for a second distance or an angle."},
          kEdges,
          kBody,
          kName}},
        {"combine", "Joins, cuts or intersects a body with others.", true,
         {{"body", Name, true, "The body that changes. It keeps its name."},
          {"tools", Names, true, "The other bodies."},
          {"operation", Choice, false, "What to do. Default: join.", {"join", "cut", "intersect"}},
          {"keep", Flag, false, "Keep the other bodies as well. Default: false."},
          kName}},
        {"set_parameter", "Creates or changes a named value that other dimensions can use.", false,
         {{"name", Name, true, "Name of the parameter."}, {"value", Value, true, "Number or expression with a unit, such as \"20 mm\", \"width / 2\" or \"width - 12 mm\". A length needs its unit here and in sums: \"20\" is a plain number and can't be added to a length."}}},
        {"delete_parameter", "Removes a parameter that nothing uses.", false, {{"name", Name, true, "Name of the parameter."}}},
        {"set_check", "Creates or changes a design check: a rule that the finished part must meet, such as \"at most 200 mm long\". Checks are stored in the part and can be made before the geometry exists.", false,
         {{"name", Name, true, "Name of the check."},
          {"measure", Choice, true,
           "What to measure. \"size\" is the longest side of the surrounding box, \"solids\" the number of separate pieces, \"overlap\" the volume that bodies have in common. \"distance\" is the shortest one between two faces or edges, "
           "\"spacing\" the one between parallel planes or axes, such as two holes.",
           {"size_x", "size_y", "size_z", "size", "volume", "area", "mass", "bodies", "solids", "faces", "overlap", "distance", "spacing", "angle", "length", "radius", "diameter"}},
          {"of", Names, false, "Which face, or edge as \"face & face\". Two of them for distance, spacing and angle; one for length, radius, diameter, and if wanted for area."},
          {"body", Name, false, "Only this body, instead of the whole part."},
          {"equals", Value, false, "The wanted value. Lengths in mm, angles in degrees, mass in kg."},
          {"at_least", Value, false, "The smallest allowed value."},
          {"at_most", Value, false, "The largest allowed value."},
          {"tolerance", Value, false, "Allowed difference for \"equals\". Default: 0.001 mm or degrees, 0.01% for area, volume and mass, and none for numbers of things."}}},
        {"delete_check", "Removes a design check.", false, {{"name", Name, true, "Name of the check."}}},
        {"edit", "Changes a feature. Only what depends on it is calculated again.", false,
         {{"feature", Name, true, "Name of the feature."},
          {"item", Name, false, "For a sketch: name of the shape or constraint to change, such as a distance."},
          {"set", Object, true, "The values to change. null goes back to the default."}}},
        {"delete", "Removes a feature, or parts of a sketch.", false,
         {{"feature", Name, true, "Name of the feature."}, {"items", Names, false, "For a sketch: shapes and constraints to remove. Constraints on removed shapes go as well. Leave out to remove the whole feature."}}},
        {"part", "Sets the part data used in title blocks and parts lists.", false,
         {{"number", Text, false, "Part number."},
          {"title", Text, false, "Title of the part."},
          {"material", Text, false, "Material."},
          {"density", Number, false, "Density in kg/m3, for the mass."},
          {"revision", Text, false, "Revision."},
          {"author", Text, false, "Author."}}},
        {"undo", "Undoes the last step.", false, {}},
        {"redo", "Redoes the last undone step.", false, {}},
    };
    return all;
}

const std::vector<Definition> &shape_definitions() {
    const Param name{"name", Name, false, "Name of the shape. Chosen automatically if left out."};
    const Param construction{"construction", Flag, false, "Only there to refer to; not part of the outline."};
    static const std::vector<Definition> all{
        {"line", "A straight line. Its points are \"line1.start\" and \"line1.end\".", false, {{"from", Point2, true, "Start."}, {"to", Point2, true, "End."}, construction, name}},
        {"circle", "A circle. Its point is \"circle1.centre\".", false, {{"centre", Point2, true, "Centre."}, {"diameter", Length, true, "Diameter."}, construction, name}},
        {"arc", "Part of a circle. Its points are \"arc1.start\", \"arc1.end\" and \"arc1.centre\".", false,
         {{"centre", Point2, true, "Centre."}, {"from", Point2, true, "Start. Its distance from the centre is the radius."}, {"to", Point2, true, "End."}, {"clockwise", Flag, false, "Direction from start to end. Default: false."}, construction, name}},
        {"point", "A point, only there to refer to.", false, {{"at", Point2, true, "Position."}, name}},
        {"rectangle", "Four lines that stay a rectangle, called rectangle1_bottom, rectangle1_right, rectangle1_top and rectangle1_left.", false,
         {{"size", Point2, true, "Lengths in x and y."},
          {"corner", Point2, false, "Corner with the smallest x and y. Default: [0, 0]."},
          {"centre", Point2, false, "Centre, instead of the corner. Also adds the point rectangle1_centre."},
          construction,
          name}},
    };
    return all;
}

const std::vector<Definition> &constraint_definitions() {
    const auto make = [](const char *constraint, const char *help, const char *of) {
        return Definition{constraint, help, false, {{"of", Names, true, of}, {"name", Name, false, "Name of the constraint. Chosen automatically if left out."}}};
    };
    const auto size = [&](const char *constraint, const char *help, const char *of, ParamType type = Length) {
        Definition d = make(constraint, help, of);
        d.params.insert(d.params.begin() + 1, {"value", type, true, "The value."});
        return d;
    };
    static const std::vector<Definition> all{
        make("coincident", "Points lie on each other, or on a line, circle or arc.", "Two or more points; or points and one line, circle or arc. \"origin\", \"x_axis\" and \"y_axis\" can always be used."),
        make("horizontal", "Runs along x.", "Lines, or two points."),
        make("vertical", "Runs along y.", "Lines, or two points."),
        make("parallel", "Runs in the same direction.", "Two or more lines."),
        make("perpendicular", "At a right angle.", "Two lines."),
        make("tangent", "Touches smoothly.", "A line and a circle or arc, or two circles or arcs."),
        make("equal", "The same length or radius.", "Two or more lines, or two or more circles or arcs."),
        make("concentric", "The same centre.", "Two or more circles, arcs or points."),
        make("symmetric", "Mirrored.", "Two points or two circles, and then the line or point in the middle."),
        make("midpoint", "The point is in the middle of the line.", "A point and then a line."),
        make("fixed", "Stays exactly where it is drawn.", "Shapes or points."),
        size("distance", "A length or distance.", "A line, for its length; or two points or lines."),
        size("distance_x", "The distance in x only.", "A line or two points."),
        size("distance_y", "The distance in y only.", "A line or two points."),
        size("angle", "An angle. Between two lines from 0 to 180 deg: at their common corner, or otherwise between their directions from start to end. For one line: from the x axis, counter-clockwise.", "One or two lines.", Angle),
        size("radius", "The radius.", "Circles or arcs."),
        size("diameter", "The diameter.", "Circles or arcs."),
    };
    return all;
}

Json example(const std::string &command) {
    static const Json all = Json::parse(R"({
        "box": {"size": ["40 mm", 30, 15], "corner": [30, 15, 20]},
        "cylinder": {"diameter": 20, "height": 30, "centre": [50, 30, 0]},
        "cone": {"diameter": 20, "top_diameter": 10, "height": 15, "centre": [50, 30, 20]},
        "torus": {"diameter": 30, "thickness": 6, "centre": [50, 30, 20], "operation": "cut"},
        "sphere": {"diameter": 16, "centre": [50, 30, 20], "operation": "cut"},
        "hole": {"diameter": "8 mm", "at": [[15, 15, 20], [85, 15, 20]], "depth": 12},
        "sketch": {"name": "slot", "plane": "plate/top", "shapes": [{"shape": "rectangle", "name": "r", "centre": [50, 30], "size": [40, 10]}], "constraints": [{"constraint": "distance", "of": "r_bottom", "value": "36 mm"}]},
        "extrude": {"sketch": "outline", "distance": 30},
        "revolve": {"sketch": "outline", "axis": "y_axis", "angle": 90},
        "import": {"file": "bearing.step", "operation": "new"},
        "draw": {"sketch": "outline", "shapes": [{"shape": "circle", "centre": [55, 35], "diameter": 8}]},
        "fillet": {"radius": 3, "edges": [{"between": ["plate/top", "plate/left"]}]},
        "chamfer": {"distance": 2, "edges": [{"face": "plate/top"}]},
        "combine": {"body": "plate", "tools": ["lid"], "operation": "cut"},
        "set_parameter": {"name": "width", "value": "100 mm"},
        "delete_parameter": {"name": "width"},
        "set_check": {"name": "fits_the_printer", "measure": "size", "at_most": "200 mm"},
        "delete_check": {"name": "fits_the_printer"},
        "edit": {"feature": "plate", "set": {"size": [120, 60, 20]}},
        "delete": {"feature": "outline"},
        "part": {"number": "A-1", "title": "Plate", "material": "S235JR", "density": 7850},
        "undo": {},
        "redo": {}
    })");
    if (!all.contains(command)) return nullptr;
    Json out{{"cmd", command}};
    out.update(all[command]);
    return out;
}

const Definition *find_definition(const std::string &name) {
    const auto &all = definitions();
    const auto it = std::find_if(all.begin(), all.end(), [&](const Definition &d) { return d.name == name; });
    return it == all.end() ? nullptr : &*it;
}

void validate(const Definition &definition, const Json &args) {
    std::vector<std::string> known;
    for (const Param &p : definition.params) known.push_back(p.name);
    for (const auto &[key, value] : args.items()) {
        const auto p = std::find_if(definition.params.begin(), definition.params.end(), [&](const Param &q) { return q.name == key; });
        if (p == definition.params.end()) throw Error(quoted(definition.name) + " has no value called " + quoted(key) + "." + did_you_mean(key, known));
        check_value(definition, *p, value);
    }
    for (const Param &p : definition.params)
        if (p.required && !args.contains(p.name)) throw Error(quoted(definition.name) + " needs " + quoted(p.name) + ": " + p.help);
}

// Also gives every value one form, so that nobody else has to deal with variants: a single name becomes a list, a single point a
// list of points, and "-z" becomes [0, 0, -1].
Json resolve(const Definition &definition, const Json &args, const ParameterLookup &lookup) {
    const auto value = [&](const Json &v, const std::string &what, ParamType type) {
        const Quantity q = v.is_string() ? evaluate(v.get_ref<const std::string &>(), lookup) : Quantity{v.get<double>(), 0, 0};
        if (!std::isfinite(q.value)) throw Error(quoted(what) + " is not a finite number.");
        return type == Angle ? to_angle(q, what) : type == Number ? to_number(q, what) : to_length(q, what);
    };
    const auto point = [&](const Json &v, const std::string &what) {
        Json out = Json::array();
        for (const Json &c : v) out.push_back(value(c, what, Length));
        return out;
    };
    Json out = Json::object();
    for (const Param &p : definition.params) {
        if (!args.contains(p.name)) continue;
        const Json &v = args.at(p.name);
        switch (p.type) {
        case Length:
        case Angle:
        case Number: out[p.name] = value(v, p.name, p.type); break;
        case Point:
        case Point2: out[p.name] = point(v, p.name); break;
        case Names: out[p.name] = v.is_string() ? Json::array({v}) : v; break;
        case Shapes:
        case Constraints: {
            const char *key = p.type == Shapes ? "shape" : "constraint";
            Json list = Json::array();
            for (const Json &item : v) try {
                    Json q = resolve(item_definition(p.type == Shapes ? shape_definitions() : constraint_definitions(), key, item), item, lookup);
                    q[key] = item[key];
                    list.push_back(std::move(q));
                } catch (const Error &error) {
                    throw Error(item.value("name", std::string(key)) + ": " + error.what());
                }
            out[p.name] = std::move(list);
            break;
        }
        case Points: {
            Json list = Json::array();
            if (is_point(v)) list.push_back(point(v, p.name));
            else
                for (const Json &q : v) list.push_back(point(q, p.name));
            out[p.name] = std::move(list);
            break;
        }
        case Direction:
            if (v.is_string()) out[p.name] = axis(v.get<std::string>());
            else {
                Json list = Json::array();
                for (const Json &c : v) list.push_back(value(c, p.name, Number));
                out[p.name] = std::move(list);
            }
            break;
        case Edges: break; // what counts is which edges were picked, not how they were described
        default: out[p.name] = v;
        }
    }
    return out;
}

void each_expression(const Definition &definition, const Json &args, const std::function<void(const std::string &)> &use) {
    const std::function<void(const Json &)> visit = [&](const Json &v) {
        if (v.is_string()) use(v.get<std::string>());
        else if (v.is_array())
            for (const Json &c : v) visit(c);
    };
    for (const Param &p : definition.params) {
        if (!args.contains(p.name)) continue;
        const Json &v = args.at(p.name);
        switch (p.type) {
        case Length:
        case Angle:
        case Number:
        case Value:
        case Point:
        case Point2:
        case Points: visit(v); break;
        case Direction:
            if (v.is_array()) visit(v);
            break;
        case Shapes:
        case Constraints: {
            const char *key = p.type == Shapes ? "shape" : "constraint";
            for (const Json &item : v) each_expression(item_definition(p.type == Shapes ? shape_definitions() : constraint_definitions(), key, item), item, use);
            break;
        }
        default: break; // "edges" only used its expressions when the edges were picked
        }
    }
}

namespace {
Json object_schema(const Definition &d, const char *key);

// The JSON Schema of one value. It must never refuse what check_value accepts.
Json type_of(const Param &p) {
    const Json value{{"type", {"number", "string"}}};
    const Json triple{{"type", "array"}, {"items", value}, {"minItems", 3}, {"maxItems", 3}};
    switch (p.type) {
    case Length:
    case Angle:
    case Number:
    case Value: return value;
    case Flag: return {{"type", "boolean"}};
    case Choice: return {{"type", "string"}, {"enum", p.choices}};
    case Direction: return {{"anyOf", {{{"enum", {"x", "-x", "y", "-y", "z", "-z"}}}, triple}}};
    case Point: return triple;
    case Point2: return {{"type", "array"}, {"items", value}, {"minItems", 2}, {"maxItems", 2}};
    case Points: return {{"anyOf", {triple, {{"type", "array"}, {"items", triple}, {"minItems", 1}}}}};
    case Names: {
        Json name{{"type", "string"}};
        if (!p.choices.empty()) name["enum"] = p.choices;
        return {{"anyOf", {name, {{"type", "array"}, {"items", name}, {"minItems", 1}}}}};
    }
    case Commands: {
        Json names = Json::array();
        for (const Definition &c : definitions()) names.push_back(c.name);
        return {{"type", "array"}, {"items", {{"type", "object"}, {"properties", {{"cmd", {{"type", "string"}, {"enum", names}}}}}, {"required", {"cmd"}}}}, {"minItems", 1}};
    }
    case Edges: return {{"type", "array"}, {"items", {{"type", "object"}}}, {"minItems", 1}};
    case Object: return {{"type", "object"}};
    case Shapes:
    case Constraints: {
        Json kinds = Json::array();
        for (const Definition &d : p.type == Shapes ? shape_definitions() : constraint_definitions()) kinds.push_back(object_schema(d, p.type == Shapes ? "shape" : "constraint"));
        return {{"type", "array"}, {"items", {{"oneOf", kinds}}}};
    }
    case Text:
    case Content:
    case Name: break;
    }
    return {{"type", "string"}};
}

Json object_schema(const Definition &d, const char *key) { // "key" holds the name of the definition; without one, only the values
    Json properties = Json::object(), required = Json::array();
    if (key) properties[key] = {{"const", d.name}}, required.push_back(key);
    for (const Param &p : d.params) {
        Json q = type_of(p);
        const bool length = p.type == Length || p.type == Point || p.type == Points || p.type == Point2;
        q["description"] = p.help + (length ? " Plain numbers are mm." : p.type == Angle ? " Plain numbers are degrees." : "");
        properties[p.name] = std::move(q);
        if (p.required) required.push_back(p.name);
    }
    return {{"title", d.name}, {"description", d.help}, {"type", "object"}, {"properties", properties}, {"required", required}, {"additionalProperties", false}};
}
} // namespace

Json schema_of(const Definition &definition) { return object_schema(definition, nullptr); }

Json schema() {
    Json commands = Json::array();
    for (const Definition &d : definitions()) commands.push_back(object_schema(d, "cmd")), commands.back()["examples"] = Json::array({example(d.name)});
    return {{"$schema", "https://json-schema.org/draft/2020-12/schema"}, {"title", "Commands"}, {"oneOf", commands}};
}

} // namespace cad
