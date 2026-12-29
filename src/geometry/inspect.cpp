// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Finds faces and edges by name, and asks the kernel what they are. A name can stand for several pieces, because a cut can divide a
// face. They are then measured together.
#include "inspect.hpp"

#include "error.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Elips.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <gp_Vec.hxx>

namespace cad::geometry {
namespace {

struct Found {
    std::vector<TopoDS_Shape> pieces;
    bool edges = false;
};

// All pieces with this name. "a & b" means the edges between two faces, anything else is a face.
Found find(const Shape &shape, const std::string &what) {
    const naming::NamedShape &model = shape.get();
    const std::vector<std::string> names = face_names(shape);
    const auto known = [&](const std::string &name) {
        if (std::find(names.begin(), names.end(), name) == names.end()) throw Error("There is no face called \"" + name + "\"." + did_you_mean(name, names));
        return name;
    };
    Found out;
    if (const std::size_t both = what.find(" & "); both != std::string::npos) {
        const std::set<std::string> wanted{known(what.substr(0, both)), known(what.substr(both + 3))};
        ShapeToShapes edges;
        TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, edges);
        for (int i = 1; i <= edges.Extent(); ++i) {
            if (BRep_Tool::Degenerated(TopoDS::Edge(edges.FindKey(i)))) continue;
            std::set<std::string> faces;
            for (const TopoDS_Shape &face : edges.FindFromIndex(i))
                if (const auto it = model.names.find(face); it != model.names.end()) faces.insert(it->second);
            if (faces == wanted) out.pieces.push_back(edges.FindKey(i));
        }
        out.edges = true;
        if (out.pieces.empty()) throw Error("The faces \"" + *wanted.begin() + "\" and \"" + *wanted.rbegin() + "\" don't meet along an edge.");
        return out;
    }
    known(what);
    ShapeMap faces;
    TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i)
        if (const auto it = model.names.find(faces(i)); it != model.names.end() && it->second == what) out.pieces.push_back(faces(i));
    return out;
}

Vec3 plain(const gp_XYZ &v) { return {v.X(), v.Y(), v.Z()}; }

Item describe(const TopoDS_Shape &piece, bool edge) {
    Item out;
    GProp_GProps p;
    const auto axis = [&](const gp_Ax1 &a) { out.direction = plain(a.Direction().XYZ()), out.position = plain(a.Location().XYZ()); };
    if (edge) {
        BRepGProp::LinearProperties(piece, p);
        out.length = p.Mass();
        const BRepAdaptor_Curve curve(TopoDS::Edge(piece));
        switch (curve.GetType()) {
        case GeomAbs_Line: out.kind = "line", axis(curve.Line().Position()); break;
        case GeomAbs_Circle: out.kind = "circle", axis(curve.Circle().Axis()), out.radius = curve.Circle().Radius(); break;
        case GeomAbs_Ellipse: out.kind = "ellipse", axis(curve.Ellipse().Axis()); break;
        default: out.kind = "curve";
        }
        return out;
    }
    BRepGProp::SurfaceProperties(piece, p, 1e-9);
    out.area = std::abs(p.Mass());
    const BRepAdaptor_Surface surface(TopoDS::Face(piece));
    switch (surface.GetType()) {
    case GeomAbs_Plane: {
        out.kind = "flat face";
        gp_Ax1 normal = surface.Plane().Axis();
        if (surface.Plane().Direct() == (piece.Orientation() == TopAbs_REVERSED)) normal.Reverse(); // outwards
        axis(normal);
        break;
    }
    case GeomAbs_Cylinder: out.kind = "cylinder", axis(surface.Cylinder().Axis()), out.radius = surface.Cylinder().Radius(); break;
    case GeomAbs_Cone: out.kind = "cone", axis(surface.Cone().Axis()); break;
    case GeomAbs_Sphere: out.kind = "sphere", out.position = plain(surface.Sphere().Location().XYZ()), out.radius = surface.Sphere().Radius(); break;
    case GeomAbs_Torus: out.kind = "torus", axis(surface.Torus().Axis()), out.radius = surface.Torus().MinorRadius(); break;
    default: out.kind = "free-form face";
    }
    return out;
}

Item describe(const Found &found) {
    Item out = describe(found.pieces[0], found.edges);
    out.pieces = static_cast<int>(found.pieces.size());
    for (std::size_t i = 1; i < found.pieces.size(); ++i) {
        const Item next = describe(found.pieces[i], found.edges);
        out.area += next.area, out.length += next.length;
        if (next.kind != out.kind) out.kind = found.edges ? "curve" : "free-form face", out.radius = {}, out.direction = {}, out.position = {};
        if (out.radius && next.radius && std::abs(*out.radius - *next.radius) > 1e-7) out.radius = {};
    }
    return out;
}

// The outward normal of a face in the middle of one of its edges, and the direction from the edge into the face.
bool look_from_edge(const TopoDS_Edge &edge, const TopoDS_Face &face, gp_Vec &normal, gp_Vec &inwards) {
    double from = 0, to = 0;
    const Handle(Geom2d_Curve) line = BRep_Tool::CurveOnSurface(edge, face, from, to);
    if (line.IsNull()) return false;
    const double middle = (from + to) / 2;
    const gp_Pnt2d uv = line->Value(middle);
    gp_Pnt p;
    gp_Vec u, v, along;
    BRepAdaptor_Surface(face).D1(uv.X(), uv.Y(), p, u, v);
    normal = u.Crossed(v);
    if (face.Orientation() == TopAbs_REVERSED) normal.Reverse();
    BRepAdaptor_Curve(edge).D1(middle, p, along);
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        if (!it.Current().IsSame(edge)) continue;
        if (it.Current().Orientation() == TopAbs_REVERSED) along.Reverse();
        break;
    }
    if (normal.Magnitude() < 1e-12 || along.Magnitude() < 1e-12) return false;
    normal.Normalize();
    inwards = normal.Crossed(along.Normalized()); // the face lies to the left of its edges, seen from outside
    return true;
}

std::string corner_at(const TopoDS_Edge &edge, const TopoDS_Face &first, const TopoDS_Face &second) {
    gp_Vec n1, n2, into1, into2;
    if (!look_from_edge(edge, first, n1, into1) || !look_from_edge(edge, second, n2, into2)) return {};
    if (n1.Crossed(n2).Magnitude() < 0.01 && n1.Dot(n2) > 0) return "smooth"; // less than about half a degree
    return into1.Dot(n2) < 0 ? "outside" : "inside";
}

// "hole" or "shaft" for a cylinder that goes all the way round, otherwise nothing.
std::string roundness(const TopoDS_Face &face) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Cylinder || surface.LastUParameter() - surface.FirstUParameter() < 2 * std::numbers::pi - 1e-6) return {};
    gp_Pnt p;
    gp_Vec u, v;
    surface.D1(surface.FirstUParameter(), (surface.FirstVParameter() + surface.LastVParameter()) / 2, p, u, v);
    gp_Vec normal = u.Crossed(v), out(surface.Cylinder().Location(), p);
    if (face.Orientation() == TopAbs_REVERSED) normal.Reverse();
    const gp_Vec axis(surface.Cylinder().Axis().Direction());
    out -= axis * out.Dot(axis);
    return normal.Dot(out) < 0 ? "hole" : "shaft";
}

} // namespace

Item inspect(const Shape &shape, const std::string &what) {
    perf::Zone zone(perf::Subsystem::Geometry);
    if (!shape) throw Error("There is no geometry to measure yet.");
    return guarded("Measuring", [&] { return describe(find(shape, what)); });
}

std::vector<Listed> list_faces(const Shape &shape) {
    perf::Zone zone(perf::Subsystem::Geometry);
    std::vector<Listed> out;
    if (!shape) return out;
    return guarded("Measuring", [&] {
        const naming::NamedShape &model = shape.get();
        ShapeMap faces;
        TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
        std::vector<std::string> order;
        std::map<std::string, std::vector<TopoDS_Shape>> pieces;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const auto name = model.names.find(faces(i));
            if (name == model.names.end()) continue;
            std::vector<TopoDS_Shape> &list = pieces[name->second];
            if (list.empty()) order.push_back(name->second);
            list.push_back(faces(i));
        }
        for (const std::string &name : order) {
            GProp_GProps all;
            for (const TopoDS_Shape &face : pieces[name]) {
                GProp_GProps p;
                BRepGProp::SurfaceProperties(face, p, 1e-9);
                all.Add(p);
            }
            out.push_back({{name}, describe({pieces[name], false}), plain(all.CentreOfMass().XYZ()), {}, roundness(TopoDS::Face(pieces[name][0]))});
        }
        return std::move(out);
    });
}

std::vector<Listed> list_edges(const Shape &shape) {
    perf::Zone zone(perf::Subsystem::Geometry);
    std::vector<Listed> out;
    if (!shape) return out;
    return guarded("Measuring", [&] {
        const naming::NamedShape &model = shape.get();
        ShapeToShapes edges;
        TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, edges);
        for (int i = 1; i <= edges.Extent(); ++i) {
            const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
            if (BRep_Tool::Degenerated(edge)) continue;
            std::set<std::string> faces;
            for (const TopoDS_Shape &face : edges.FindFromIndex(i))
                if (const auto it = model.names.find(face); it != model.names.end()) faces.insert(it->second);
            if (faces.size() != 2) continue;
            const ShapeList &sides = edges.FindFromIndex(i);
            out.push_back({{faces.begin(), faces.end()}, describe(edge, true), plain(naming::edge_position(edge).XYZ()), corner_at(edge, TopoDS::Face(sides.First()), TopoDS::Face(sides.Last())), {}});
        }
        return std::move(out);
    });
}

Between inspect(const Shape &shape, const std::string &first, const std::string &second) {
    perf::Zone zone(perf::Subsystem::Geometry);
    if (!shape) throw Error("There is no geometry to measure yet.");
    return guarded("Measuring", [&] {
        const Found f = find(shape, first), s = find(shape, second);
        const auto together = [](const Found &found) {
            TopoDS_Compound out;
            BRep_Builder().MakeCompound(out);
            for (const TopoDS_Shape &piece : found.pieces) BRep_Builder().Add(out, piece);
            return out;
        };
        BRepExtrema_DistShapeShape search(together(f), together(s));
        if (!search.IsDone() || search.NbSolution() < 1) throw Error("The kernel could not find the distance.");
        Between out;
        out.distance = search.Value(), out.from = plain(search.PointOnShape1(1).XYZ()), out.to = plain(search.PointOnShape2(1).XYZ());

        const Item a = describe(f), b = describe(s);
        if (!a.direction || !b.direction) return out;
        const auto dot = [](const Vec3 &p, const Vec3 &q) { return p.x * q.x + p.y * q.y + p.z * q.z; };
        const Vec3 &u = *a.direction, &v = *b.direction, way{b.position->x - a.position->x, b.position->y - a.position->y, b.position->z - a.position->z};
        const Vec3 cross{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        const double between = std::atan2(std::sqrt(dot(cross, cross)), std::abs(dot(u, v))); // exact for tiny angles as well
        const bool flat_a = a.kind == "flat face", flat_b = b.kind == "flat face";
        out.angle = flat_a == flat_b ? between : std::numbers::pi / 2 - between;
        if (*out.angle > 1e-9) return out;
        out.angle = 0;
        if (flat_a || flat_b) out.spacing = std::abs(dot(way, flat_a ? u : v));
        else {
            const double along = dot(way, u);
            out.spacing = std::sqrt(std::max(0.0, dot(way, way) - along * along));
        }
        return out;
    });
}

} // namespace cad::geometry
