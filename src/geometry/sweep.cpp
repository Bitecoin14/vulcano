// SPDX-License-Identifier: LGPL-2.1-or-later
// Solids from sketches: extrude and revolve.
#include "check_boolean.hpp"
#include "expression.hpp"
#include "geometry.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"
#include "text.hpp"

#include <cmath>
#include <numbers>
#include <optional>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

namespace cad::geometry {
namespace {

using naming::NamedShape;
using sketch::Edge;
using sketch::Kind;
using sketch::Loop;
using sketch::Point2;

constexpr double kFullTurn = 2 * std::numbers::pi;

gp_Vec vector(const Vec3 &v) { return {v.x, v.y, v.z}; }
gp_Pnt point(const Vec3 &v) { return {v.x, v.y, v.z}; }
Vec3 plain(const gp_XYZ &v) { return {v.X(), v.Y(), v.Z()}; }
gp_Pnt lift(const Frame &f, Point2 p) { return point(f.origin).Translated(vector(f.x) * p.x + vector(f.y) * p.y); }

struct FlatFace {
    TopoDS_Face face;
    std::vector<std::pair<TopoDS_Edge, std::string>> edges; // with the names of the sketch lines
};

// Lifts an outline from the plane of the sketch into space. Neighbours share their corner, and "edges" remembers which line of the
// sketch became which edge, because the faces are named after them. Ends that don't meet exactly get a corner that is large enough
// for the gap.
TopoDS_Wire make_wire(const Frame &frame, const Loop &loop, std::vector<std::pair<TopoDS_Edge, std::string>> &edges) {
    BRepBuilderAPI_MakeWire wire;
    const auto circle = [&](const Edge &e) { return gp_Circ(gp_Ax2(lift(frame, e.centre), gp_Dir(e.left_turn ? vector(frame.normal) : -vector(frame.normal)), gp_Dir(vector(frame.x))), e.radius); };
    const auto add = [&](const BRepBuilderAPI_MakeEdge &made, const Edge &e) {
        if (!const_cast<BRepBuilderAPI_MakeEdge &>(made).IsDone()) throw Error("The kernel could not use " + e.name + " as part of the outline.");
        wire.Add(const_cast<BRepBuilderAPI_MakeEdge &>(made).Edge());
        edges.emplace_back(wire.Edge(), e.name);
    };
    if (loop[0].kind == Kind::Circle) add(BRepBuilderAPI_MakeEdge(circle(loop[0])), loop[0]);
    else {
        std::vector<TopoDS_Vertex> corners;
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Edge &before = loop[(i + loop.size() - 1) % loop.size()], &e = loop[i];
            corners.push_back(BRepBuilderAPI_MakeVertex(lift(frame, e.from)));
            double gap = std::hypot(before.to.x - e.from.x, before.to.y - e.from.y);
            for (const Edge *side : {&before, &e})
                if (side->kind == Kind::Arc) gap = std::max(gap, std::abs(std::hypot(e.from.x - side->centre.x, e.from.y - side->centre.y) - side->radius));
            if (gap > 1e-8) BRep_Builder().UpdateVertex(corners.back(), 1e-7 + 1.5 * gap);
        }
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const TopoDS_Vertex &from = corners[i], &to = corners[(i + 1) % loop.size()];
            if (loop[i].kind == Kind::Line) add(BRepBuilderAPI_MakeEdge(from, to), loop[i]);
            else add(BRepBuilderAPI_MakeEdge(circle(loop[i]), from, to), loop[i]);
        }
    }
    if (!wire.IsDone()) throw Error("The kernel could not join the outline that starts at " + loop[0].name + ".");
    return wire.Wire();
}

std::vector<FlatFace> make_faces(const Frame &frame, const sketch::Profile &profile) {
    const gp_Pln plane(gp_Ax3(point(frame.origin), gp_Dir(vector(frame.normal)), gp_Dir(vector(frame.x))));
    std::vector<FlatFace> out;
    for (const sketch::Region &region : profile.regions) {
        FlatFace &f = out.emplace_back();
        BRepBuilderAPI_MakeFace face(plane, make_wire(frame, region.outer, f.edges), true);
        for (const Loop &hole : region.holes) face.Add(make_wire(frame, hole, f.edges));
        if (!face.IsDone()) throw Error("The kernel could not fill the outline that starts at " + region.outer[0].name + ".");
        f.face = face.Face();
    }
    return out;
}

// Is the middle of a straight edge inside this flat face?
bool lies_in(const TopoDS_Edge &edge, const TopoDS_Face &face) {
    const BRepAdaptor_Curve curve(edge);
    const BRepAdaptor_Surface surface(face);
    if (curve.GetType() != GeomAbs_Line || surface.GetType() != GeomAbs_Plane) return false;
    const gp_Pnt p = curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2);
    if (surface.Plane().Distance(p) > 1e-6) return false;
    double u = 0, v = 0;
    ElSLib::Parameters(surface.Plane(), p, u, v);
    return BRepClass_FaceClassifier(face, gp_Pnt2d(u, v), 1e-7).State() == TopAbs_IN;
}

// Sweeps every region and names the new faces. The volume must be the one from the formula, which doesn't involve the kernel.
template <class Sweep> Shape sweep(const std::vector<FlatFace> &faces, double volume, const std::string &name, const std::string &sketch, Sweep &&make) {
    NamedShape out;
    TopoDS_Compound all;
    BRep_Builder().MakeCompound(all);
    for (const FlatFace &f : faces) {
        auto op = make(f.face);
        if (!op.IsDone()) throw Error("The kernel could not make this shape.");
        TopoDS_Shape solid = op.Shape();
        if (accurate_volume(solid) < 0) solid.Reverse();
        ShapeMap made;
        TopExp::MapShapes(solid, TopAbs_FACE, made);
        const auto note = [&](const TopoDS_Shape &face, const std::string &text) {
            if (!face.IsNull() && made.Contains(face)) out.names.emplace(face, name + "/" + text);
        };
        for (const auto &[edge, line] : f.edges) {
            const std::string text = "side(" + sketch + "/" + line + ")";
            const std::size_t before = out.names.size();
            for (const TopoDS_Shape &side : op.Generated(edge)) note(side, text);
            // A line at a right angle to the axis makes a flat ring in a full turn. The kernel doesn't use the line itself then,
            // and doesn't report the ring either.
            if (out.names.size() == before)
                for (int i = 1; i <= made.Extent(); ++i)
                    if (out.names.find(made(i)) == out.names.end() && lies_in(edge, TopoDS::Face(made(i)))) note(made(i), text);
        }
        note(op.FirstShape(), "start"), note(op.LastShape(), "end");
        if (faces.size() == 1) out.shape = solid;
        else BRep_Builder().Add(all, solid);
    }
    if (faces.size() > 1) out.shape = all;
    const double made = accurate_volume(out.shape);
    if (!(std::abs(made - volume) <= 1e-6 * volume) || !BRepCheck_Analyzer(out.shape).IsValid())
        throw Error("The kernel gave a wrong result: " + format(made) + " mm3 instead of " + format(volume) + " mm3. Changing the sketch slightly may help.");
    return Shape(std::move(out));
}

} // namespace

Frame frame_on(const Vec3 &p, const Vec3 &normal) {
    gp_Vec n = vector(normal);
    if (n.Magnitude() < 1e-9) throw Error("The plane has no direction.");
    n.Normalize();
    const bool level = std::abs(n.Z()) > 1 - 1e-12;
    if (level) n = gp_Vec(0, 0, n.Z() > 0 ? 1 : -1);
    gp_Vec x, y;
    if (level) x = gp_Vec(1, 0, 0), y = n.Crossed(x);
    else {
        y = gp_Vec(0, 0, 1) - n * n.Z();
        y.Normalize();
        x = y.Crossed(n);
    }
    return {plain((n * n.Dot(vector(p))).XYZ()), plain(x.XYZ()), plain(y.XYZ()), plain(n.XYZ())};
}

Frame face_frame(const Shape &shape, const std::string &name) {
    const NamedShape &model = shape.get();
    ShapeMap faces;
    TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
    std::optional<gp_Pln> plane;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto it = model.names.find(faces(i));
        if (it == model.names.end() || it->second != name) continue;
        const TopoDS_Face face = TopoDS::Face(faces(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane) throw Error("The face \"" + name + "\" is not flat, so nothing can be sketched on it.");
        gp_Pln here = surface.Plane();
        gp_Dir normal = here.Axis().Direction();
        if (!here.Direct()) normal.Reverse(); // the surface's own normal is x cross y
        if (face.Orientation() == TopAbs_REVERSED) normal.Reverse();
        here = gp_Pln(here.Location(), normal);
        if (plane && (plane->Distance(here.Location()) > 1e-6 || plane->Axis().Direction().Dot(normal) < 1 - 1e-12)) throw Error("Several faces called \"" + name + "\" lie at different heights. Sketch on another face, or on an offset plane.");
        if (!plane) plane = here;
    }
    if (!plane) throw Error("There is no face called \"" + name + "\"." + did_you_mean(name, face_names(shape)));
    return frame_on(plain(plane->Location().XYZ()), plain(plane->Axis().Direction().XYZ()));
}

std::pair<double, double> extent(const Shape &shape, const Vec3 &from, const Vec3 &direction) {
    Bnd_Box box;
    BRepBndLib::Add(shape.get().shape, box, false); // the exact box takes longer than the cut
    const gp_Pnt low = box.CornerMin(), high = box.CornerMax();
    double least = 1e300, most = -1e300;
    for (const double x : {low.X(), high.X()})
        for (const double y : {low.Y(), high.Y()})
            for (const double z : {low.Z(), high.Z()}) {
                const double along = gp_Vec(point(from), gp_Pnt(x, y, z)).Dot(vector(direction));
                least = std::min(least, along), most = std::max(most, along);
            }
    return {least, most};
}

Shape extrude(const Frame &frame, const sketch::Profile &profile, double from, double to, const std::string &name, const std::string &sketch) {
    perf::Zone zone(perf::Subsystem::Geometry);
    const double length = std::abs(to - from);
    if (!(length > 1e-4)) throw Error("The distance must be greater than 0.0001 mm, but is " + format(length) + " mm.");
    if (length > 1e6) throw Error("The distance can be 1,000,000 mm at most.");
    return guarded("The extrusion", [&] {
        const gp_Vec n = vector(frame.normal);
        Frame start = frame;
        start.origin = plain(point(frame.origin).Translated(n * from).XYZ());
        return sweep(make_faces(start, profile), sketch::measure(profile).area * length, name, sketch, [&](const TopoDS_Face &face) { return BRepPrimAPI_MakePrism(face, n * (to - from)); });
    });
}

Shape revolve(const Frame &frame, const sketch::Profile &profile, Point2 p, Point2 direction, double from, double to, const std::string &name, const std::string &sketch) {
    perf::Zone zone(perf::Subsystem::Geometry);
    const double angle = std::abs(to - from);
    if (!(angle > 1e-6) || angle > kFullTurn * (1 + 1e-12)) throw Error("The angle must be greater than 0 and at most 360 deg, but is " + format(angle * 180 / std::numbers::pi) + " deg.");
    const auto [low, high] = sketch::reach(profile, p, direction);
    if (low < -1e-6 && high > 1e-6) throw Error("The outline lies on both sides of the axis: " + format(std::round(-low * 1000) / 1000) + " mm on one side and " + format(std::round(high * 1000) / 1000) + " mm on the other. It has to stay on one side.");
    return guarded("The revolution", [&] {
        const double size = std::hypot(direction.x, direction.y);
        const gp_Dir along(vector(frame.x) * direction.x + vector(frame.y) * direction.y);
        const gp_Ax1 axis(lift(frame, p), along), turning_axis = to > from ? axis : axis.Reversed();
        // Pappus: the area times the way its centre travels.
        const sketch::Area a = sketch::measure(profile);
        const double turning = std::abs(direction.x * (a.moment_y - a.area * p.y) - direction.y * (a.moment_x - a.area * p.x)) / size;
        gp_Trsf turn;
        turn.SetRotation(axis, from);
        Frame start = frame;
        if (from != 0) {
            start.origin = plain(point(frame.origin).Transformed(turn).XYZ());
            start.x = plain(vector(frame.x).Transformed(turn).XYZ()), start.y = plain(vector(frame.y).Transformed(turn).XYZ()), start.normal = plain(vector(frame.normal).Transformed(turn).XYZ());
        }
        const bool full = angle > kFullTurn * (1 - 1e-12);
        return sweep(make_faces(start, profile), turning * angle, name, sketch, [&](const TopoDS_Face &face) { return full ? BRepPrimAPI_MakeRevol(face, turning_axis) : BRepPrimAPI_MakeRevol(face, turning_axis, angle); });
    });
}

} // namespace cad::geometry
