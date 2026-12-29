// SPDX-License-Identifier: LGPL-2.1-or-later
//
// carry_names passes names on from the old faces to the new ones after an operation. make_ref describes an edge by the names around
// it, and resolve finds the edge that still fits this description.
#include "naming.hpp"
#include "occt_types.hpp"

#include "perf.hpp"

#include <algorithm>

#include <BRepAdaptor_Curve.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAbs_CurveType.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

namespace cad::naming {
namespace {

using AncestorMap = ShapeToShapes;

struct Ancestors {
    AncestorMap edge_faces, vertex_faces;
    explicit Ancestors(const TopoDS_Shape &shape) {
        TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, edge_faces);
        TopExp::MapShapesAndAncestors(shape, TopAbs_VERTEX, TopAbs_FACE, vertex_faces);
    }
};

std::set<std::string> names_of(const AncestorMap &map, const TopoDS_Shape &key, const FaceNames &names) {
    std::set<std::string> out;
    if (!map.Contains(key)) return out;
    for (const TopoDS_Shape &face : map.FindFromKey(key)) {
        const auto it = names.find(face);
        out.insert(it == names.end() ? "?" : it->second);
    }
    return out;
}

EdgeRef describe(const NamedShape &model, const Ancestors &ancestors, const TopoDS_Edge &edge) {
    EdgeRef ref;
    ref.faces = names_of(ancestors.edge_faces, edge, model.names);
    TopoDS_Vertex first, last;
    TopExp::Vertices(edge, first, last);
    const std::array<TopoDS_Vertex, 2> vertices{first, last};
    for (std::size_t i = 0; i < 2; ++i) {
        if (vertices[i].IsNull()) continue;
        for (const std::string &name : names_of(ancestors.vertex_faces, vertices[i], model.names))
            if (!ref.faces.count(name)) ref.ends[i].insert(name);
    }
    const BRepAdaptor_Curve curve(edge);
    ref.curve_type = static_cast<int>(curve.GetType());
    const gp_Pnt position = edge_position(edge);
    ref.position = {position.X(), position.Y(), position.Z()};
    ref.length = GCPnts_AbscissaPoint::Length(curve);
    return ref;
}

// "side(sketch1/l1)" is the parent of "side(sketch1/l1.2)": line l1 was split and this is its second piece.
bool is_descendant(const std::string &parent, const std::string &child) {
    const auto strip = [](const std::string &s) { return !s.empty() && s.back() == ')' ? s.substr(0, s.size() - 1) : s; };
    const std::string p = strip(parent), c = strip(child);
    return c.size() > p.size() + 1 && c.compare(0, p.size(), p) == 0 && c[p.size()] == '.';
}

enum class Kinship { Exact, Descendant, Ancestor };

bool matches(const std::string &wanted, const std::string &actual, Kinship allowed) {
    if (wanted == actual) return true;
    if (allowed == Kinship::Descendant) return is_descendant(wanted, actual);
    if (allowed == Kinship::Ancestor) return is_descendant(actual, wanted);
    return false;
}

bool same_faces(const std::set<std::string> &wanted, const std::set<std::string> &actual, Kinship allowed) {
    if (wanted.size() != actual.size()) return false;
    return std::all_of(wanted.begin(), wanted.end(), [&](const std::string &w) {
        return std::any_of(actual.begin(), actual.end(), [&](const std::string &a) { return matches(w, a, allowed); });
    });
}

bool end_matches(const std::set<std::string> &wanted, const std::set<std::string> &actual) {
    if (wanted.empty() || actual.empty()) return wanted.empty() && actual.empty();
    return std::any_of(wanted.begin(), wanted.end(), [&](const std::string &w) {
        return std::any_of(actual.begin(), actual.end(), [&](const std::string &a) {
            return matches(w, a, Kinship::Descendant) || matches(w, a, Kinship::Ancestor);
        });
    });
}

struct Candidate {
    TopoDS_Edge edge;
    EdgeRef now;
    std::array<bool, 2> end_hit{}; // which ends of the stored reference this edge still touches
    int score() const { return int{end_hit[0]} + int{end_hit[1]}; }
};

void match_ends(const EdgeRef &ref, Candidate &c) {
    // The direction of an edge may flip, so try both ways round and keep the better one.
    const std::array<bool, 2> straight{end_matches(ref.ends[0], c.now.ends[0]), end_matches(ref.ends[1], c.now.ends[1])};
    const std::array<bool, 2> flipped{end_matches(ref.ends[0], c.now.ends[1]), end_matches(ref.ends[1], c.now.ends[0])};
    c.end_hit = int{flipped[0]} + int{flipped[1]} > int{straight[0]} + int{straight[1]} ? flipped : straight;
}

std::vector<Candidate> find_candidates(const EdgeRef &ref, const NamedShape &model, const Ancestors &ancestors,
                                       Kinship allowed) {
    std::vector<Candidate> out;
    for (int i = 1; i <= ancestors.edge_faces.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(ancestors.edge_faces.FindKey(i));
        if (!same_faces(ref.faces, names_of(ancestors.edge_faces, edge, model.names), allowed)) continue;
        Candidate c{edge, describe(model, ancestors, edge), {}};
        match_ends(ref, c);
        out.push_back(std::move(c));
    }
    return out;
}

bool same_geometry(const EdgeRef &a, const EdgeRef &b) {
    constexpr double tolerance = 1e-6; // mm; deliberately strict, "nearby" is not good enough
    return a.curve_type == b.curve_type && gp_Pnt(a.position.x, a.position.y, a.position.z).Distance(gp_Pnt(b.position.x, b.position.y, b.position.z)) < tolerance &&
           std::abs(a.length - b.length) < tolerance;
}

Resolution one(const Candidate &c, bool geometry = false) { return {Status::Found, {c.edge}, geometry}; }

Resolution all(Status status, const std::vector<Candidate> &candidates) {
    Resolution r{status, {}, false};
    for (const Candidate &c : candidates) r.edges.push_back(c.edge);
    return r;
}

} // namespace

const char *to_string(Status status) {
    switch (status) {
    case Status::Found: return "found";
    case Status::Split: return "split";
    case Status::Lost: return "lost";
    case Status::Ambiguous: return "ambiguous";
    }
    return "?";
}

gp_Pnt edge_position(const TopoDS_Edge &edge) {
    const BRepAdaptor_Curve curve(edge);
    if (curve.GetType() == GeomAbs_Circle) return curve.Circle().Location();
    return curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2);
}

EdgeRef make_ref(const NamedShape &model, const TopoDS_Edge &edge) {
    return describe(model, Ancestors(model.shape), edge);
}

Resolution resolve(const EdgeRef &ref, const NamedShape &model) {
    perf::Zone zone(perf::Subsystem::Naming);
    const Ancestors ancestors(model.shape);

    std::vector<Candidate> found;
    for (const Kinship allowed : {Kinship::Exact, Kinship::Descendant, Kinship::Ancestor}) {
        found = find_candidates(ref, model, ancestors, allowed);
        if (!found.empty()) break;
    }
    if (found.empty()) return {};
    if (found.size() == 1) return one(found.front());

    // Several edges lie between the same two faces. First look for the only one that keeps both ends.
    const auto full = std::count_if(found.begin(), found.end(), [](const Candidate &c) { return c.score() == 2; });
    if (full == 1) return one(*std::find_if(found.begin(), found.end(), [](const Candidate &c) { return c.score() == 2; }));

    if (full == 0) {
        // Different pieces hold on to different ends: one edge was cut into pieces.
        const auto holds = [&](std::size_t end) {
            return std::count_if(found.begin(), found.end(), [&](const Candidate &c) { return c.end_hit[end]; });
        };
        if (holds(0) == 1 && holds(1) == 1) return all(Status::Split, found);
        // Only one end survives, and only one edge touches it.
        if (holds(0) + holds(1) == 1)
            return one(*std::find_if(found.begin(), found.end(), [](const Candidate &c) { return c.score() == 1; }));
    }

    const auto identical = std::count_if(found.begin(), found.end(), [&](const Candidate &c) { return same_geometry(ref, c.now); });
    if (identical == 1)
        return one(*std::find_if(found.begin(), found.end(), [&](const Candidate &c) { return same_geometry(ref, c.now); }), true);
    return all(Status::Ambiguous, found);
}

FaceNames carry_names(BRepBuilderAPI_MakeShape &operation, const std::vector<Source> &sources) {
    perf::Zone zone(perf::Subsystem::Naming);
    ShapeMap result_faces;
    TopExp::MapShapes(operation.Shape(), TopAbs_FACE, result_faces);
    FaceNames out;
    for (const Source &source : sources) {
        // Collected per source first, because the order inside a hash map depends on memory addresses.
        FaceNames found;
        const auto add = [&](const TopoDS_Shape &face, const std::string &name) {
            if (!result_faces.Contains(face) || out.count(face)) return; // an earlier source already named it
            const auto [it, added] = found.emplace(face, source.prefix + name);
            if (!added && source.prefix + name < it->second) it->second = source.prefix + name;
        };
        for (const auto &[face, name] : source.shape.names) {
            const ShapeList &modified = operation.Modified(face);
            if (modified.IsEmpty()) add(face, name);
            else
                for (const TopoDS_Shape &m : modified) add(m, name);
        }
        out.merge(found);
    }
    return out;
}

int count_unnamed(const NamedShape &model) {
    ShapeMap faces;
    TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
    int missing = 0;
    for (int i = 1; i <= faces.Extent(); ++i) missing += model.names.count(faces(i)) == 0;
    return missing;
}

} // namespace cad::naming
