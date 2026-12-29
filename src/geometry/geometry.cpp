// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Basic shapes, booleans, fillets, chamfers, measuring and checking. The pattern is always the same: call the kernel, pass the
// names of the faces on, and check the result with another method before anyone gets it.
#include "geometry.hpp"

#include "check_boolean.hpp"
#include "error.hpp"
#include "expression.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <mutex>
#include <set>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Ax2.hxx>

namespace cad::geometry {
namespace {

using naming::NamedShape;
using perf::Subsystem;

gp_Pnt point(const Vec3 &v) { return {v.x, v.y, v.z}; }
Vec3 vec(const gp_Pnt &p) { return {p.X(), p.Y(), p.Z()}; }

void need_positive(double value, const char *what) {
    if (!(value > 1e-4)) throw Error(std::string(what) + " must be greater than 0.0001 mm, but is " + format(value) + " mm.");
    if (value > 1e6) throw Error(std::string(what) + " can be 1,000,000 mm at most.");
}

Bnd_Box bounds(const TopoDS_Shape &shape) {
    Bnd_Box box;
    BRepBndLib::AddOptimal(shape, box, false, false);
    return box;
}

double area(const TopoDS_Shape &shape) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(shape, p, 1e-7);
    return p.Mass();
}

int count(const TopoDS_Shape &shape, TopAbs_ShapeEnum type) {
    ShapeMap map;
    TopExp::MapShapes(shape, type, map);
    return map.Extent();
}

template <class Operation> NamedShape run_boolean(const NamedShape &base, const std::vector<Shape> &tools, bool simplify) {
    perf::Zone zone(Subsystem::Boolean);
    Operation op;
    ShapeList arguments, tool_list;
    arguments.Append(base.shape);
    std::vector<naming::Source> sources{{base, ""}};
    for (const Shape &tool : tools) tool_list.Append(tool.get().shape), sources.push_back({tool.get(), ""});
    op.SetArguments(arguments);
    op.SetTools(tool_list);
    op.SetRunParallel(tools.size() >= 10); // slower below that, see docs/M0-RESULTS.md
    op.Build();
    if (!op.IsDone() || op.HasErrors()) return {};
    if (simplify) op.SimplifyResult(true, true); // no seam between faces that lie in one plane
    return {op.Shape(), naming::carry_names(op, sources)};
}

std::vector<TopoDS_Shape> plain(const std::vector<Shape> &shapes) {
    std::vector<TopoDS_Shape> out;
    for (const Shape &s : shapes) out.push_back(s.get().shape);
    return out;
}

bool right(Operation operation, const NamedShape &base, const std::vector<Shape> &tools, const NamedShape &result) {
    perf::Zone zone(Subsystem::Checking);
    return !result.shape.IsNull() && check_boolean(operation, base.shape, plain(tools), result.shape).empty();
}

std::vector<EdgeRef> refs(const Shape &shape, const std::function<bool(const std::set<std::string> &)> &wanted) {
    const NamedShape &model = shape.get();
    ShapeToShapes edges;
    TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, edges);
    std::vector<EdgeRef> out;
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        if (BRep_Tool::Degenerated(edge)) continue;
        std::set<std::string> faces;
        for (const TopoDS_Shape &face : edges.FindFromIndex(i))
            if (const auto it = model.names.find(face); it != model.names.end()) faces.insert(it->second);
        if (wanted(faces)) out.push_back(naming::make_ref(model, edge));
    }
    return out;
}

std::string joined(const std::set<std::string> &names, const char *between) {
    std::string out;
    for (const std::string &n : names) out += (out.empty() ? "" : between) + n;
    return out;
}

std::vector<TopoDS_Edge> find_edges(const Shape &shape, const std::vector<EdgeRef> &wanted) {
    std::vector<TopoDS_Edge> out;
    for (const EdgeRef &ref : wanted) {
        const naming::Resolution found = naming::resolve(ref, shape.get());
        const std::string where = "The edge between " + joined(ref.faces, " and ");
        if (found.status == naming::Status::Lost) throw Error(where + " no longer exists. Pick another edge, or undo the change that removed it.");
        if (found.status == naming::Status::Ambiguous)
            throw Error(where + " can't be told apart from " + std::to_string(found.edges.size() - 1) + " others any more. Pick it again.");
        for (const TopoDS_Edge &edge : found.edges)
            if (std::none_of(out.begin(), out.end(), [&](const TopoDS_Edge &e) { return e.IsSame(edge); })) out.push_back(edge);
    }
    return out;
}

// Rounds or bevels edges and names the new faces after their neighbours.
template <class Builder> NamedShape treat_edges(const NamedShape &model, Builder &op, const std::string &name, const std::string &kind) {
    op.Build();
    if (!op.IsDone()) return {};
    ShapeToShapes edge_faces, vertex_faces;
    TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, edge_faces);
    TopExp::MapShapesAndAncestors(model.shape, TopAbs_VERTEX, TopAbs_FACE, vertex_faces);
    const auto neighbours = [&](const ShapeList &faces) {
        std::set<std::string> names;
        for (const TopoDS_Shape &face : faces)
            if (const auto it = model.names.find(face); it != model.names.end()) names.insert(it->second);
        return joined(names, "|");
    };
    NamedShape made;
    for (int i = 1; i <= op.NbContours(); ++i)
        for (int k = 1; k <= op.NbEdges(i); ++k) {
            const TopoDS_Edge edge = op.Edge(i, k);
            for (const TopoDS_Shape &face : op.Generated(edge))
                if (face.ShapeType() == TopAbs_FACE) made.names.emplace(face, name + "/" + kind + "(" + neighbours(edge_faces.FindFromKey(edge)) + ")");
        }
    for (int i = 1; i <= vertex_faces.Extent(); ++i)
        for (const TopoDS_Shape &face : op.Generated(vertex_faces.FindKey(i)))
            if (face.ShapeType() == TopAbs_FACE) made.names.emplace(face, name + "/corner(" + neighbours(vertex_faces.FindFromIndex(i)) + ")");
    NamedShape out{op.Shape(), naming::carry_names(op, {{model, ""}})};
    ShapeMap faces;
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (const auto &[face, text] : made.names)
        if (faces.Contains(face)) out.names.emplace(face, text);
    return out;
}

// A rounded or bevelled edge changes the volume a little and nothing else. This finds results that are valid but wrong.
bool plausible(const NamedShape &before, const NamedShape &after, const std::vector<TopoDS_Edge> &edges, double size) {
    perf::Zone zone(Subsystem::Checking);
    if (after.shape.IsNull() || !BRepCheck_Analyzer(after.shape).IsValid()) return false;
    if (count(after.shape, TopAbs_SOLID) != count(before.shape, TopAbs_SOLID)) return false;
    double length = 0;
    for (const TopoDS_Edge &edge : edges) {
        GProp_GProps p;
        BRepGProp::LinearProperties(edge, p);
        length += p.Mass();
    }
    const double change = std::abs(accurate_volume(after.shape, 1e-5) - accurate_volume(before.shape, 1e-5));
    return change > 0 && change < 4 * size * size * (length + 4 * size);
}

// The face next to the edge that has this name, or is a piece of it.
TopoDS_Face side_face(const ShapeToShapes &faces, const NamedShape &model, const TopoDS_Edge &edge, const std::string &name) {
    std::set<std::string> there;
    for (const TopoDS_Shape &face : faces.FindFromKey(edge)) {
        const auto it = model.names.find(face);
        if (it == model.names.end()) continue;
        if (it->second == name || it->second.rfind(name + ".", 0) == 0) return TopoDS::Face(face);
        there.insert(it->second);
    }
    throw Error("The edge between " + joined(there, " and ") + " does not touch the face \"" + name + "\", on which the distance is measured.");
}

// "scale" makes all lengths smaller, to find out what still works.
NamedShape try_edges(const Shape &shape, const std::vector<TopoDS_Edge> &edges, const Bevel &wanted, double scale, const std::string &name, bool round) {
    const double size = wanted.distance * scale, second = wanted.angle > 0 ? size * std::tan(wanted.angle) : wanted.second > 0 ? wanted.second * scale : size;
    perf::Zone zone(Subsystem::Fillet);
    const NamedShape &model = shape.get();
    NamedShape out;
    try {
        if (round) {
            BRepFilletAPI_MakeFillet op(model.shape);
            for (const TopoDS_Edge &edge : edges) op.Add(size, edge);
            out = treat_edges(model, op, name, "round");
        } else {
            BRepFilletAPI_MakeChamfer op(model.shape);
            ShapeToShapes faces;
            TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, faces);
            for (const TopoDS_Edge &edge : edges) {
                if (wanted.side.empty()) op.Add(size, edge);
                else if (wanted.angle > 0) op.AddDA(size, wanted.angle, edge, side_face(faces, model, edge, wanted.side));
                else op.Add(size, second, edge, side_face(faces, model, edge, wanted.side));
            }
            out = treat_edges(model, op, name, "bevel");
        }
    } catch (const Standard_Failure &) {
        out = {};
    }
    if (!plausible(model, out, edges, std::max(size, second))) out = {};
    zone.set_result(out.shape.IsNull() ? perf::Result::Failed : perf::Result::Done);
    return out;
}

Shape change_edges(const Shape &shape, const std::vector<EdgeRef> &wanted, const Bevel &bevel, const std::string &name, bool round) {
    const double size = bevel.distance;
    const char *what = round ? "The radius" : "The chamfer";
    need_positive(size, what);
    const std::vector<TopoDS_Edge> edges = find_edges(shape, wanted);
    if (edges.empty()) throw Error("There is no edge to work on.");
    NamedShape result = try_edges(shape, edges, bevel, 1, name, round);
    if (!result.shape.IsNull()) return Shape(std::move(result));
    // Look for the largest size that does work, so that the message helps.
    double works = 0, fails = size;
    for (int i = 0; i < 8; ++i) {
        const double middle = (works + fails) / 2;
        (try_edges(shape, edges, bevel, middle / size, name, round).shape.IsNull() ? fails : works) = middle;
    }
    if (works <= 0) throw Error(std::string(what) + " of " + format(size) + " mm does not work on this edge, and smaller sizes don't either.");
    throw Error(std::string(what) + " of " + format(size) + " mm is too large here. About " + format(std::floor(works * 100) / 100) + " mm still works.");
}

} // namespace

struct Shape::Known {
    std::once_flag once;
    Measures measures;
};
Shape::Shape(NamedShape shape) : data_(std::make_shared<const NamedShape>(std::move(shape))), known_(std::make_shared<Known>()) {}

Shape make_box(const Vec3 &corner, const Vec3 &size, const std::string &name) {
    perf::Zone zone(Subsystem::Geometry);
    need_positive(size.x, "The length in x"), need_positive(size.y, "The length in y"), need_positive(size.z, "The length in z");
    NamedShape out{BRepPrimAPI_MakeBox(point(corner), size.x, size.y, size.z).Shape(), {}};
    ShapeMap faces;
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        GProp_GProps p;
        BRepGProp::SurfaceProperties(faces(i), p);
        const double x = (p.CentreOfMass().X() - corner.x) / size.x, y = (p.CentreOfMass().Y() - corner.y) / size.y, z = (p.CentreOfMass().Z() - corner.z) / size.z;
        const char *side = x < 0.25 ? "left" : x > 0.75 ? "right" : y < 0.25 ? "front" : y > 0.75 ? "back" : z < 0.25 ? "bottom" : "top";
        out.names.emplace(faces(i), name + "/" + side);
    }
    return Shape(std::move(out));
}

Shape make_cylinder(const Vec3 &centre, const Vec3 &direction, double diameter, double height, const std::string &name) {
    perf::Zone zone(Subsystem::Geometry);
    need_positive(diameter, "The diameter"), need_positive(height, "The height");
    if (std::hypot(direction.x, direction.y, direction.z) < 1e-9) throw Error("The direction has no length.");
    BRepPrimAPI_MakeCylinder op(gp_Ax2(point(centre), gp_Dir(direction.x, direction.y, direction.z)), diameter / 2, height);
    NamedShape out{op.Shape(), {}};
    out.names.emplace(op.Cylinder().LateralFace(), name + "/side");
    out.names.emplace(op.Cylinder().BottomFace(), name + "/bottom");
    out.names.emplace(op.Cylinder().TopFace(), name + "/top");
    return Shape(std::move(out));
}

Shape make_cone(const Vec3 &centre, const Vec3 &direction, double diameter, double top, double height, const std::string &name) {
    perf::Zone zone(Subsystem::Geometry);
    need_positive(diameter, "The diameter"), need_positive(height, "The height");
    if (top < 0) throw Error("The top diameter can't be negative, but is " + format(top) + " mm.");
    if (std::abs(diameter - top) < 1e-4) throw Error("Both ends have the same diameter. Use a cylinder.");
    if (std::hypot(direction.x, direction.y, direction.z) < 1e-9) throw Error("The direction has no length.");
    BRepPrimAPI_MakeCone op(gp_Ax2(point(centre), gp_Dir(direction.x, direction.y, direction.z)), diameter / 2, top / 2, height);
    NamedShape out{op.Shape(), {}};
    out.names.emplace(op.Cone().LateralFace(), name + "/side");
    out.names.emplace(op.Cone().BottomFace(), name + "/bottom");
    if (top > 0) out.names.emplace(op.Cone().TopFace(), name + "/top");
    return Shape(std::move(out));
}

Shape make_torus(const Vec3 &centre, const Vec3 &direction, double diameter, double thickness, const std::string &name) {
    perf::Zone zone(Subsystem::Geometry);
    need_positive(diameter, "The diameter"), need_positive(thickness, "The thickness");
    if (thickness > diameter - 1e-4) throw Error("The thickness must be smaller than the diameter (" + format(diameter) + " mm), but is " + format(thickness) + " mm. The ring would run into itself.");
    if (std::hypot(direction.x, direction.y, direction.z) < 1e-9) throw Error("The direction has no length.");
    NamedShape out{BRepPrimAPI_MakeTorus(gp_Ax2(point(centre), gp_Dir(direction.x, direction.y, direction.z)), diameter / 2, thickness / 2).Shape(), {}};
    for (TopExp_Explorer it(out.shape, TopAbs_FACE); it.More(); it.Next()) out.names.emplace(it.Current(), name + "/surface");
    return Shape(std::move(out));
}

Shape make_sphere(const Vec3 &centre, double diameter, const std::string &name) {
    perf::Zone zone(Subsystem::Geometry);
    need_positive(diameter, "The diameter");
    NamedShape out{BRepPrimAPI_MakeSphere(point(centre), diameter / 2).Shape(), {}};
    for (TopExp_Explorer it(out.shape, TopAbs_FACE); it.More(); it.Next()) out.names.emplace(it.Current(), name + "/surface");
    return Shape(std::move(out));
}

double reach(const Shape &shape, const Vec3 &from) {
    Bnd_Box box; // the quick one, which can be a little too large. The exact one takes longer than the cut
    BRepBndLib::Add(shape.get().shape, box, false);
    const gp_Pnt low = box.CornerMin(), high = box.CornerMax(), p = point(from);
    double far = 0;
    for (const double x : {low.X(), high.X()})
        for (const double y : {low.Y(), high.Y()})
            for (const double z : {low.Z(), high.Z()}) far = std::max(far, p.Distance(gp_Pnt(x, y, z)));
    return far + 1;
}

BooleanResult cut(const Shape &base, const std::vector<Shape> &tools) {
    return guarded("The cut", [&] {
        BooleanResult out;
        NamedShape result = run_boolean<BRepAlgoAPI_Cut>(base.get(), tools, false);
        if (!right(Operation::Cut, base.get(), tools, result)) {
            // Second try: one at a time. Rarely needed, but it finds out which tool is to blame.
            Shape so_far = base;
            for (std::size_t i = 0; i < tools.size(); ++i) {
                NamedShape next = run_boolean<BRepAlgoAPI_Cut>(so_far.get(), {tools[i]}, false);
                if (!right(Operation::Cut, so_far.get(), {tools[i]}, next)) out.failed.push_back(static_cast<int>(i));
                else so_far = Shape(std::move(next));
            }
            out.shape = so_far;
        } else out.shape = Shape(std::move(result));
        std::set<std::string> left;
        for (const auto &[face, name] : out.shape.get().names) left.insert(name);
        for (std::size_t i = 0; i < tools.size(); ++i) {
            const auto &names = tools[i].get().names;
            const bool trace = std::any_of(names.begin(), names.end(), [&](const auto &n) { return left.count(n.second) > 0; });
            if (!trace && std::find(out.failed.begin(), out.failed.end(), static_cast<int>(i)) == out.failed.end()) out.no_effect.push_back(static_cast<int>(i));
        }
        if (count(out.shape.get().shape, TopAbs_SOLID) == 0) throw Error("The cut removes the whole body.");
        return out;
    });
}

Shape join(const Shape &base, const Shape &tool) {
    return guarded("The join", [&] {
        for (const bool simplify : {true, false}) {
            NamedShape result = run_boolean<BRepAlgoAPI_Fuse>(base.get(), {tool}, simplify);
            if (right(Operation::Join, base.get(), {tool}, result)) return Shape(std::move(result));
        }
        throw Error("The kernel gave a wrong result for this join, so it was not used. Moving or resizing the body slightly may help.");
    });
}

Shape intersect(const Shape &base, const Shape &tool) {
    return guarded("The intersection", [&] {
        NamedShape result = run_boolean<BRepAlgoAPI_Common>(base.get(), {tool}, false);
        if (!result.shape.IsNull() && count(result.shape, TopAbs_SOLID) == 0) throw Error("The two bodies have no volume in common.");
        if (!right(Operation::Intersect, base.get(), {tool}, result))
            throw Error("The kernel gave a wrong result for this intersection, so it was not used. Moving or resizing the body slightly may help.");
        return Shape(std::move(result));
    });
}

double overlap(const Shape &a, const Shape &b) {
    perf::Zone zone(Subsystem::Geometry);
    if (!a || !b) return 0;
    const Bnd_Box first = bounds(a.get().shape), second = bounds(b.get().shape);
    if (first.IsOut(second)) return 0;
    return guarded("Looking for an overlap", [&] {
        NamedShape common = run_boolean<BRepAlgoAPI_Common>(a.get(), {b}, false);
        if (!right(Operation::Intersect, a.get(), {b}, common)) throw Error("The kernel gave a wrong result for the overlap of two bodies, so it is not known.");
        return common.shape.IsNull() || count(common.shape, TopAbs_SOLID) == 0 ? 0.0 : accurate_volume(common.shape);
    });
}

std::vector<EdgeRef> edges_between(const Shape &shape, const std::string &face1, const std::string &face2) {
    return refs(shape, [&](const std::set<std::string> &faces) { return faces == std::set<std::string>{face1, face2}; });
}
std::vector<EdgeRef> edges_of(const Shape &shape, const std::string &face) {
    return refs(shape, [&](const std::set<std::string> &faces) { return faces.size() > 1 && faces.count(face) > 0; });
}

Shape fillet(const Shape &shape, const std::vector<EdgeRef> &edges, double radius, const std::string &name) {
    Bevel size;
    size.distance = radius;
    return change_edges(shape, edges, size, name, true);
}
Shape chamfer(const Shape &shape, const std::vector<EdgeRef> &edges, const Bevel &bevel, const std::string &name) {
    if (bevel.second < 0) need_positive(bevel.second, "The second distance");
    if (bevel.angle != 0 && !(bevel.angle > 0.01 && bevel.angle < 1.56)) throw Error("The angle of the chamfer must be between 1 and 89 deg.");
    return change_edges(shape, edges, bevel, name, false);
}

std::size_t memory(const Shape &shape) { return own_memory({shape})[0]; }

std::vector<std::size_t> own_memory(const std::vector<Shape> &shapes) {
    std::vector<std::size_t> out;
    ShapeMap seen;
    for (const Shape &shape : shapes) {
        std::size_t bytes = 0;
        // Rough averages for OCCT's faces, edges and vertices with their curves, surfaces and names. Free-form surfaces need more.
        for (const auto &[type, each] : {std::pair{TopAbs_FACE, 1500}, std::pair{TopAbs_EDGE, 1200}, std::pair{TopAbs_VERTEX, 300}}) {
            if (!shape) break;
            const int before = seen.Extent();
            TopExp::MapShapes(shape.get().shape, type, seen);
            bytes += static_cast<std::size_t>(seen.Extent() - before) * static_cast<std::size_t>(each);
        }
        out.push_back(bytes);
    }
    return out;
}

std::vector<std::string> face_names(const Shape &shape) {
    std::set<std::string> names;
    for (const auto &[face, name] : shape.get().names) names.insert(name);
    return {names.begin(), names.end()};
}

Shape together(const std::vector<Shape> &shapes) {
    if (shapes.size() < 2) return shapes.empty() ? Shape() : shapes[0];
    TopoDS_Compound all;
    BRep_Builder().MakeCompound(all);
    NamedShape out;
    ShapeMap seen;
    for (const Shape &s : shapes) {
        const NamedShape &model = s.get();
        ShapeMap parts;
        for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) TopExp::MapShapes(model.shape, type, parts);
        bool shared = false; // a body and the cut it made have faces in common
        for (int i = 1; i <= parts.Extent() && !shared; ++i) shared = seen.Contains(parts(i));
        for (int i = 1; i <= parts.Extent(); ++i) seen.Add(parts(i));
        if (shared) {
            BRepBuilderAPI_Copy copy(model.shape);
            for (const auto &[face, name] : model.names) out.names.emplace(copy.ModifiedShape(face), name);
            BRep_Builder().Add(all, copy.Shape());
        } else {
            out.names.insert(model.names.begin(), model.names.end());
            BRep_Builder().Add(all, model.shape);
        }
    }
    out.shape = all;
    return Shape(std::move(out));
}

Measures measure(const Shape &shape) {
    const TopoDS_Shape &s = shape.get().shape;
    Measures &m = shape.known_->measures;
    std::call_once(shape.known_->once, [&] {
        perf::Zone zone(Subsystem::Geometry);
        GProp_GProps p;
        BRepGProp::VolumeProperties(s, p, 1e-7); // without the accuracy, OCCT can be 0.02% off
        m.volume = p.Mass();
        m.centre = vec(p.CentreOfMass());
        m.area = area(s);
        const Bnd_Box box = bounds(s);
        m.low = vec(box.CornerMin()), m.high = vec(box.CornerMax());
        m.solids = count(s, TopAbs_SOLID), m.faces = count(s, TopAbs_FACE), m.edges = count(s, TopAbs_EDGE);
    });
    return m;
}

std::vector<Issue> check(const Shape &shape) {
    perf::Zone zone(Subsystem::Geometry);
    // Limits for this program's own models, in mm. They are about sound geometry and don't come from a standard.
    constexpr double shortest_edge = 0.001, narrowest_face = 0.001, widest_gap = 0.01;
    if (!shape) return {{true, "The part has no geometry yet."}};
    const NamedShape &model = shape.get();
    std::vector<Issue> out;
    if (!BRepCheck_Analyzer(model.shape).IsValid()) out.push_back({true, "The kernel's validity check found a problem."});
    int solids = 0;
    for (TopExp_Explorer it(model.shape, TopAbs_SOLID); it.More(); it.Next()) {
        ++solids;
        for (TopoDS_Iterator shell(it.Current()); shell.More(); shell.Next())
            if (shell.Value().ShapeType() == TopAbs_SHELL && !BRep_Tool::IsClosed(shell.Value())) out.push_back({true, "Solid " + std::to_string(solids) + " is not closed."});
        if (!(accurate_volume(it.Current()) > 0)) out.push_back({true, "Solid " + std::to_string(solids) + " has no volume, or is inside out."});
    }
    if (solids == 0) out.push_back({true, "The part contains no solid."});
    if (solids > 1) out.push_back({false, "The body consists of " + std::to_string(solids) + " separate pieces."});

    ShapeToShapes edges;
    TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, edges);
    double gap = 0;
    int open = 0, tiny = 0;
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        gap = std::max(gap, BRep_Tool::Tolerance(edge));
        if (BRep_Tool::Degenerated(edge)) continue;
        GProp_GProps p;
        BRepGProp::LinearProperties(edge, p);
        tiny += p.Mass() < shortest_edge;
        open += edges.FindFromIndex(i).Extent() < 2;
    }
    ShapeMap vertices, faces;
    TopExp::MapShapes(model.shape, TopAbs_VERTEX, vertices);
    TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= vertices.Extent(); ++i) gap = std::max(gap, BRep_Tool::Tolerance(TopoDS::Vertex(vertices(i))));
    if (gap > widest_gap) out.push_back({true, "Faces meet with a gap of up to " + format(gap) + " mm."});
    if (open) out.push_back({true, std::to_string(open) + " edges belong to only one face, so the surface has an opening."});
    if (tiny) out.push_back({true, std::to_string(tiny) + " edges are shorter than " + format(shortest_edge) + " mm."});
    for (int i = 1; i <= faces.Extent(); ++i) {
        GProp_GProps p;
        BRepGProp::LinearProperties(faces(i), p);
        const auto name = model.names.find(faces(i));
        const std::string text = name == model.names.end() ? "Face " + std::to_string(i) : name->second;
        if (p.Mass() > 0 && 2 * area(faces(i)) / p.Mass() < narrowest_face) out.push_back({true, text + " is a sliver, narrower than " + format(narrowest_face) + " mm."});
        if (name == model.names.end()) out.push_back({true, text + " has no name, so nothing can refer to it."});
    }
    return out;
}

} // namespace cad::geometry
