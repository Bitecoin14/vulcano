// SPDX-License-Identifier: LGPL-2.1-or-later
#include "inspect.hpp"

#include "error.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Elips.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

namespace cad::geometry {
namespace {

struct Found {
    std::vector<TopoDS_Shape> pieces;
    bool edges = false;
};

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

} // namespace

Item inspect(const Shape &shape, const std::string &what) {
    perf::Zone zone(perf::Subsystem::Geometry);
    if (!shape) throw Error("There is no geometry to measure yet.");
    return guarded("Measuring", [&] { return describe(find(shape, what)); });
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
