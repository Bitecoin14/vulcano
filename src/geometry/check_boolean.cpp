// SPDX-License-Identifier: LGPL-2.1-or-later
//
// A line through a body is inside it on certain stretches. For a cut, these must be the stretches of the old body without those of
// the tools; for a join, both together. The lines start at points around each tool that are random but the same in every run. A
// difference only counts if the kernel's point test agrees, because a line can also touch an edge.
#include "check_boolean.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <memory>
#include <random>
#include <set>
#include <utility>

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <Bnd_Box2d.hxx>
#include <ElSLib.hxx>
#include <GProp_GProps.hxx>
#include <IntCurvesFace_Intersector.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

namespace cad {
namespace {

constexpr double shortest = 0.01; // mm; shorter differences along a line are rounding, not faults
constexpr double far_away = 1e6;  // mm

using Intervals = std::vector<std::pair<double, double>>; // where a line runs through material, in order

// A flat face. OCCT looks at every hole in the face for each point; this looks only at the holes near it, and prepares them when
// they are needed for the first time.
class FlatFace {
public:
    FlatFace(const TopoDS_Face &face, const gp_Pln &plane) : face_(face), plane_(plane) {
        const TopoDS_Wire outer = BRepTools::OuterWire(face);
        for (TopExp_Explorer it(face, TopAbs_WIRE); it.More(); it.Next()) {
            const TopoDS_Wire wire = TopoDS::Wire(it.Current());
            Bnd_Box2d box;
            BRepTools::AddUVBounds(face, wire, box);
            box.Enlarge(1e-3);
            Loop &loop = loops_.emplace_back();
            box.Get(loop.u0, loop.v0, loop.u1, loop.v1);
            loop.outer = wire.IsSame(outer);
            loop.wire = wire;
        }
    }

    enum class Hit { None, Crosses, Unclear };
    Hit cross(const gp_Lin &line, double &position) {
        const double slope = line.Direction().Dot(plane_.Axis().Direction());
        const double height = gp_Vec(line.Location(), plane_.Location()).Dot(gp_Vec(plane_.Axis().Direction()));
        if (std::abs(slope) < 1e-9) return std::abs(height) < 1e-6 ? Hit::Unclear : Hit::None;
        position = height / slope;
        double u, v;
        ElSLib::Parameters(plane_, line.Location().Translated(gp_Vec(line.Direction()) * position), u, v);
        for (Loop &loop : loops_) {
            if (u < loop.u0 || u > loop.u1 || v < loop.v0 || v > loop.v1) {
                if (loop.outer) return Hit::None;
                continue;
            }
            if (!loop.region) {
                TopoDS_Shape alone = face_.EmptyCopied(); // the same face with only this loop
                BRep_Builder().Add(alone, loop.wire);
                loop.region = std::make_unique<BRepTopAdaptor_FClass2d>(TopoDS::Face(alone), 1e-7);
            }
            const TopAbs_State state = loop.region->Perform(gp_Pnt2d(u, v));
            if (state == TopAbs_OUT) return Hit::None;
            if (state != TopAbs_IN) return Hit::Unclear;
        }
        return Hit::Crosses;
    }

private:
    struct Loop {
        double u0, v0, u1, v1;
        bool outer;
        TopoDS_Wire wire;
        std::unique_ptr<BRepTopAdaptor_FClass2d> region; // for a hole: everything outside it
    };
    TopoDS_Face face_;
    gp_Pln plane_;
    std::vector<Loop> loops_;
};

// Finds where lines run through one or more shapes. Only faces whose box a line touches are prepared and intersected.
class Target {
public:
    void add(const TopoDS_Shape &shape) {
        for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
            const TopoDS_Face face = TopoDS::Face(it.Current());
            Bnd_Box box;
            BRepBndLib::Add(face, box);
            Face &f = faces_.emplace_back();
            box.Get(f.low[0], f.low[1], f.low[2], f.high[0], f.high[1], f.high[2]);
            f.owner = shapes_;
            f.shape = face;
        }
        ++shapes_;
    }

    // The material of all shapes together. Returns false if the line runs along a face or through an edge, where counting
    // the crossings would be unreliable.
    bool material(const gp_Lin &line, Intervals &out) {
        hits_.clear();
        for (Face &face : faces_) {
            if (!touches(face, line)) continue;
            if (!face.flat && !face.solver) {
                const BRepAdaptor_Surface surface(face.shape);
                if (surface.GetType() == GeomAbs_Plane) face.flat = std::make_unique<FlatFace>(face.shape, surface.Plane());
                else face.solver = std::make_unique<IntCurvesFace_Intersector>(face.shape, 1e-7);
            }
            if (face.flat) {
                double position = 0;
                const FlatFace::Hit hit = face.flat->cross(line, position);
                if (hit == FlatFace::Hit::Unclear) return false;
                if (hit == FlatFace::Hit::Crosses) hits_.emplace_back(face.owner, position);
                continue;
            }
            face.solver->Perform(line, -far_away, far_away);
            if (!face.solver->IsDone()) return false;
            for (int i = 1; i <= face.solver->NbPnt(); ++i) {
                if (face.solver->State(i) != TopAbs_IN || face.solver->Transition(i) == IntCurveSurface_Tangent) return false;
                hits_.emplace_back(face.owner, face.solver->WParameter(i));
            }
        }
        std::sort(hits_.begin(), hits_.end());
        Intervals pieces;
        for (std::size_t i = 0; i < hits_.size(); i += 2) {
            if (i + 1 == hits_.size() || hits_[i].first != hits_[i + 1].first) return false; // went in but never came out
            pieces.emplace_back(hits_[i].second, hits_[i + 1].second);
        }
        std::sort(pieces.begin(), pieces.end());
        out.clear();
        for (const auto &piece : pieces)
            if (!out.empty() && piece.first <= out.back().second) out.back().second = std::max(out.back().second, piece.second);
            else out.push_back(piece);
        return true;
    }

private:
    struct Face {
        std::array<double, 3> low{}, high{};
        int owner = 0;
        TopoDS_Face shape;
        std::unique_ptr<FlatFace> flat;                    // flat faces
        std::unique_ptr<IntCurvesFace_Intersector> solver; // all others
    };

    static bool touches(const Face &face, const gp_Lin &line) {
        double from = -far_away, to = far_away;
        for (int axis = 0; axis < 3; ++axis) {
            const double p = line.Location().Coord(axis + 1), d = line.Direction().Coord(axis + 1);
            const auto a = static_cast<std::size_t>(axis);
            if (std::abs(d) < 1e-12) {
                if (p < face.low[a] || p > face.high[a]) return false;
                continue;
            }
            const double t0 = (face.low[a] - p) / d, t1 = (face.high[a] - p) / d;
            from = std::max(from, std::min(t0, t1));
            to = std::min(to, std::max(t0, t1));
        }
        return from <= to;
    }

    std::vector<Face> faces_;
    std::vector<std::pair<int, double>> hits_; // shape and position along the line
    int shapes_ = 0;
};

Intervals subtract(const Intervals &from, const Intervals &what) {
    Intervals out;
    for (auto [a, b] : from) {
        for (const auto &[c, d] : what) {
            if (d <= a || c >= b) continue;
            if (c > a) out.emplace_back(a, c);
            a = std::max(a, d);
        }
        if (a < b) out.emplace_back(a, b);
    }
    return out;
}

Intervals unite(const Intervals &a, const Intervals &b) {
    Intervals all = a, out;
    all.insert(all.end(), b.begin(), b.end());
    std::sort(all.begin(), all.end());
    for (const auto &piece : all)
        if (!out.empty() && piece.first <= out.back().second) out.back().second = std::max(out.back().second, piece.second);
        else out.push_back(piece);
    return out;
}

// OCCT's own point test. Slower and independent of the lines, so it confirms a fault before it is reported.
bool has_material(const TopoDS_Shape &shape, const gp_Pnt &p) {
    for (TopExp_Explorer it(shape, TopAbs_SOLID); it.More(); it.Next()) {
        BRepClass3d_SolidClassifier solid(it.Current(), p, 1e-6);
        if (solid.State() == TopAbs_IN) return true;
    }
    return false;
}

struct Sample {
    gp_Pnt point;
    int plane; // number of the flat face it lies on, or -1
};

std::vector<Sample> samples(const TopoDS_Shape &tool, std::mt19937 &random) {
    std::vector<Sample> out;
    int number = 0;
    for (TopExp_Explorer it(tool, TopAbs_FACE); it.More(); it.Next(), ++number) {
        const TopoDS_Face face = TopoDS::Face(it.Current());
        const BRepAdaptor_Surface surface(face);
        double u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        BRepTopAdaptor_FClass2d region(face, 1e-7);
        for (int tries = 0, found = 0; tries < 24 && found < 8; ++tries) {
            const double u = u0 + (u1 - u0) * (random() / 4294967296.0), v = v0 + (v1 - v0) * (random() / 4294967296.0);
            if (region.Perform(gp_Pnt2d(u, v)) != TopAbs_IN) continue;
            out.push_back({surface.Value(u, v), surface.GetType() == GeomAbs_Plane ? number : -1});
            ++found;
        }
    }
    return out;
}

} // namespace

double accurate_volume(const TopoDS_Shape &shape, double accuracy) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties, accuracy);
    return properties.Mass();
}

std::vector<int> check_boolean(Operation operation, const TopoDS_Shape &base, const std::vector<TopoDS_Shape> &tools, const TopoDS_Shape &result,
                               int lines_per_tool) {
    Target before, removed, after;
    before.add(base);
    after.add(result);
    for (const TopoDS_Shape &tool : tools) removed.add(tool);

    std::set<int> wrong;
    std::mt19937 random(1); // always the same lines, so that a result can be repeated
    Intervals b, t, a;
    for (std::size_t i = 0; i < tools.size(); ++i) {
        const std::vector<Sample> points = samples(tools[i], random);
        if (points.size() < 2) continue;
        for (int line_number = 0, tries = 0; line_number < lines_per_tool && tries < 4 * lines_per_tool; ++tries) {
            const Sample &p = points[random() % points.size()], &q = points[random() % points.size()];
            if ((p.plane >= 0 && p.plane == q.plane) || p.point.Distance(q.point) < 1e-3) continue;
            const gp_Lin line(p.point, gp_Dir(gp_Vec(p.point, q.point)));
            if (!before.material(line, b)) continue;
            if (b.empty() && operation != Operation::Join) { // misses the part, nothing to compare
                ++line_number;
                continue;
            }
            if (!removed.material(line, t) || !after.material(line, a)) continue;
            ++line_number;
            const Intervals expected = operation == Operation::Cut ? subtract(b, t) : operation == Operation::Join ? unite(b, t) : subtract(b, subtract(b, t));
            for (const bool left_over : {true, false})
                for (const auto &[from, to] : left_over ? subtract(a, expected) : subtract(expected, a)) {
                    if (to - from < shortest) continue;
                    const gp_Pnt middle = line.Location().Translated(gp_Vec(line.Direction()) * ((from + to) / 2));
                    if (has_material(result, middle) != left_over) continue; // the two methods disagree: not a certain fault
                    bool blamed = false;
                    if (left_over && operation == Operation::Cut)
                        for (std::size_t j = 0; j < tools.size(); ++j)
                            if (has_material(tools[j], middle)) wrong.insert(static_cast<int>(j)), blamed = true;
                    if (!blamed) wrong.insert(static_cast<int>(i));
                }
        }
    }
    return {wrong.begin(), wrong.end()};
}

} // namespace cad
