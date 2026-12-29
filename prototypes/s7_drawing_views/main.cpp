// SPDX-License-Identifier: LGPL-2.1-or-later
//
// S7: are exact drawing views correct, and fast enough?
//
// Correctness is checked against the 3D model, without trusting the drawing algorithm:
//  - rays are cast from points on every drawn line towards the viewer, to see if something is really in the way;
//  - points on every edge of the model must appear in the drawing, so a missing line is found too;
//  - three parts are also compared with line lengths worked out by hand.
#include "perf.hpp"
#include "occt_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <HLRBRep_PolyHLRToShape.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>

using cad::ShapeList;
using cad::ShapeMap;

namespace {

struct ViewDirection {
    const char *name;
    gp_Dir to_viewer, right;
};
const std::vector<ViewDirection> kViews{{"front", gp_Dir(0, -1, 0), gp_Dir(1, 0, 0)},
                                        {"top", gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)},
                                        {"left", gp_Dir(-1, 0, 0), gp_Dir(0, -1, 0)},
                                        {"angled", gp_Dir(1, -1.3, 0.8), gp_Dir(1.3, 1, 0)}};

struct Drawing {
    // As 3D curves on the part, so they can be compared with the part itself.
    std::vector<TopoDS_Edge> visible, hidden;
    // Flat lines as they would be drawn.
    double visible_length = 0, hidden_length = 0;
};

void collect(const TopoDS_Shape &compound, std::vector<TopoDS_Edge> &out) {
    if (compound.IsNull()) return;
    BRepLib::BuildCurves3d(compound);
    for (TopExp_Explorer it(compound, TopAbs_EDGE); it.More(); it.Next()) out.push_back(TopoDS::Edge(it.Current()));
}

double length(const TopoDS_Shape &compound) {
    std::vector<TopoDS_Edge> edges;
    collect(compound, edges);
    double sum = 0;
    for (const TopoDS_Edge &e : edges) sum += GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(e));
    return sum;
}

Handle(HLRBRep_Algo) compute(const TopoDS_Shape &part, const ViewDirection &view) {
    cad::perf::Zone zone(cad::perf::Subsystem::DrawingView);
    Handle(HLRBRep_Algo) algo = new HLRBRep_Algo();
    algo->Add(part);
    algo->Projector(HLRAlgo_Projector(gp_Ax2(gp::Origin(), view.to_viewer, view.right)));
    algo->Update();
    algo->Hide();
    return algo;
}

Drawing draw(const TopoDS_Shape &part, const ViewDirection &view) {
    HLRBRep_HLRToShape lines(compute(part, view));
    Drawing d;
    for (const HLRBRep_TypeOfResultingEdge type : {HLRBRep_Sharp, HLRBRep_Rg1Line, HLRBRep_RgNLine, HLRBRep_OutLine}) {
        collect(lines.CompoundOfEdges(type, true, true), d.visible);
        collect(lines.CompoundOfEdges(type, false, true), d.hidden);
    }
    d.visible_length = length(lines.VCompound()) + length(lines.OutLineVCompound());
    d.hidden_length = length(lines.HCompound()) + length(lines.OutLineHCompound());
    return d;
}

enum class Seen { Yes, No, Borderline };

// Casts rays from just beside the point. Lines on the outline of a part are borderline: one side is free, the other not.
class Eye {
public:
    Eye(const TopoDS_Shape &part, const ViewDirection &view) : direction_(view.to_viewer), axes_(gp::Origin(), view.to_viewer, view.right) {
        solid_.Load(part, 1e-7);
    }
    Seen look(const gp_Pnt &p) {
        int blocked = 0;
        constexpr int rays = 8;
        for (int i = 0; i < rays; ++i) {
            const double a = 2 * M_PI * (i + 0.37) / rays;
            const gp_Vec aside = (gp_Vec(axes_.XDirection()) * std::cos(a) + gp_Vec(axes_.YDirection()) * std::sin(a)) * 2e-3;
            solid_.Perform(gp_Lin(p.Translated(aside), direction_), 2e-2, 1e4);
            blocked += solid_.NbPnt() > 0;
        }
        return blocked == 0 ? Seen::Yes : blocked == rays ? Seen::No : Seen::Borderline;
    }

private:
    gp_Dir direction_;
    gp_Ax2 axes_;
    IntCurvesFace_ShapeIntersector solid_;
};

std::vector<gp_Pnt> samples(const TopoDS_Edge &edge, int count) {
    const BRepAdaptor_Curve curve(edge);
    std::vector<gp_Pnt> out;
    for (int i = 0; i < count; ++i) {
        // Uneven steps, to avoid landing exactly on corners and symmetry lines.
        const double t = (i + 0.41) / count;
        out.push_back(curve.Value(curve.FirstParameter() + t * (curve.LastParameter() - curve.FirstParameter())));
    }
    return out;
}

bool near_any(const gp_Pnt &p, const std::vector<TopoDS_Edge> &edges) {
    const TopoDS_Vertex v = BRepBuilderAPI_MakeVertex(p);
    return std::any_of(edges.begin(), edges.end(), [&](const TopoDS_Edge &e) {
        BRepExtrema_DistShapeShape distance(v, e);
        return distance.IsDone() && distance.Value() < 1e-3;
    });
}

struct Errors {
    int checked = 0, wrongly_visible = 0, wrongly_hidden = 0, missing = 0;
    int total() const { return wrongly_visible + wrongly_hidden + missing; }
};

Errors verify(const TopoDS_Shape &part, const ViewDirection &view, const Drawing &drawing) {
    Eye eye(part, view);
    Errors e;
    for (const TopoDS_Edge &edge : drawing.visible)
        for (const gp_Pnt &p : samples(edge, 4)) ++e.checked, e.wrongly_visible += eye.look(p) == Seen::No;
    for (const TopoDS_Edge &edge : drawing.hidden)
        for (const gp_Pnt &p : samples(edge, 4)) ++e.checked, e.wrongly_hidden += eye.look(p) == Seen::Yes;

    ShapeMap edges;
    TopExp::MapShapes(part, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges(i));
        if (BRep_Tool::Degenerated(edge)) continue;
        // Lines pointing straight at the viewer are drawn as a point, and seams of round faces are not drawn at all.
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() == GeomAbs_Line && curve.Line().Direction().IsParallel(view.to_viewer, 1e-9)) continue;
        bool seam = false;
        for (TopExp_Explorer f(part, TopAbs_FACE); f.More() && !seam; f.Next())
            seam = BRep_Tool::IsClosed(edge, TopoDS::Face(f.Current()));
        if (seam) continue;
        for (const gp_Pnt &p : samples(edge, 3)) {
            const Seen seen = eye.look(p);
            ++e.checked;
            if (seen == Seen::Yes) e.missing += !near_any(p, drawing.visible);
            else if (seen == Seen::No) e.missing += !near_any(p, drawing.hidden);
            else e.missing += !near_any(p, drawing.visible) && !near_any(p, drawing.hidden);
        }
    }
    return e;
}

TopoDS_Shape box(double x, double y, double z, double dx, double dy, double dz) {
    return BRepPrimAPI_MakeBox(gp_Pnt(x, y, z), dx, dy, dz).Shape();
}
TopoDS_Shape rod(double x, double y, double z, const gp_Dir &axis, double r, double h) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(x, y, z), axis), r, h).Shape();
}
TopoDS_Shape operator-(const TopoDS_Shape &a, const TopoDS_Shape &b) { return BRepAlgoAPI_Cut(a, b).Shape(); }
TopoDS_Shape operator+(const TopoDS_Shape &a, const TopoDS_Shape &b) { return BRepAlgoAPI_Fuse(a, b).Shape(); }

TopoDS_Shape rounded(const TopoDS_Shape &s, double r) {
    BRepFilletAPI_MakeFillet fillet(s);
    ShapeMap edges;
    TopExp::MapShapes(s, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) fillet.Add(r, TopoDS::Edge(edges(i)));
    return fillet.Shape();
}

TopoDS_Shape perforated_plate(int nx, int ny) {
    TopoDS_Shape plate = box(0, 0, 0, 10.0 * nx, 10.0 * ny, 8);
    ShapeList base, tools;
    base.Append(plate);
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) tools.Append(rod(10.0 * i + 5, 10.0 * j + 5, -1, gp::DZ(), 3, 10));
    BRepAlgoAPI_Cut op;
    op.SetArguments(base);
    op.SetTools(tools);
    op.Build();
    return op.Shape();
}

struct Part {
    const char *name;
    TopoDS_Shape shape;
};

std::vector<Part> parts() {
    const gp_Dir x = gp::DX(), y = gp::DY(), z = gp::DZ();
    return {
        {"box", box(0, 0, 0, 100, 60, 40)},
        {"box with hole", box(0, 0, 0, 100, 60, 40) - rod(30, 30, -1, z, 10, 42)},
        {"stepped shaft", rod(0, 0, 0, x, 20, 40) + rod(40, 0, 0, x, 14, 50) + rod(90, 0, 0, x, 8, 30)},
        {"L bracket", (box(0, 0, 0, 80, 50, 10) + box(0, 0, 10, 10, 50, 50)) - rod(50, 25, -1, z, 6, 12) - rod(-1, 25, 40, x, 5, 12)},
        {"rounded box", rounded(box(0, 0, 0, 60, 40, 30), 5)},
        {"cone on plate", box(-40, -40, 0, 80, 80, 10) + BRepPrimAPI_MakeCone(gp_Ax2(gp_Pnt(0, 0, 10), z), 25, 10, 30).Shape()},
        {"ball on block", box(-30, -30, 0, 60, 60, 20) + BRepPrimAPI_MakeSphere(gp_Pnt(0, 0, 30), 18).Shape()},
        {"ring", BRepPrimAPI_MakeTorus(gp_Ax2(gp::Origin(), z), 40, 10).Shape()},
        {"pipe tee", (rod(-50, 0, 0, x, 20, 100) + rod(0, 0, 0, z, 14, 50)) - rod(-51, 0, 0, x, 15, 102) - rod(0, 0, 0, z, 10, 51)},
        {"open box with post", (box(0, 0, 0, 90, 70, 40) - box(5, 5, 5, 80, 60, 40)) + rod(45, 35, 5, z, 8, 45)},
        {"part with slanted cut", box(0, 0, 0, 80, 50, 40) - rod(60, -10, 60, gp_Dir(0.3, 1, 0.1), 30, 90)},
        {"cross-drilled bar", rod(0, 0, 0, y, 15, 80) - rod(0, 25, -20, z, 6, 40) - rod(-20, 55, 0, x, 6, 40)},
    };
}

bool close(double a, double b) { return std::abs(a - b) < 1e-4; }

bool check_by_hand() {
    // Lengths of flat lines, worked out on paper. The box's hidden lines lie exactly behind visible ones.
    const Drawing plain = draw(box(0, 0, 0, 100, 60, 40), kViews[0]);
    const Drawing drilled = draw(box(0, 0, 0, 100, 60, 40) - rod(30, 30, -1, gp::DZ(), 10, 42), kViews[1]);
    const Drawing drilled_front = draw(box(0, 0, 0, 100, 60, 40) - rod(30, 30, -1, gp::DZ(), 10, 42), kViews[0]);
    const double outline = 2 * (100 + 40), circle = 2 * M_PI * 10;
    const bool a = close(plain.visible_length, outline);
    const bool b = close(drilled.visible_length, 2 * (100 + 60) + circle);
    // The two sides of the hole (40 long each) are hidden; so are its rims, seen edge-on (20 wide).
    const bool c = close(drilled_front.visible_length, outline) && drilled_front.hidden_length >= 80;
    std::printf("Compared with hand calculation: box %s, hole from above %s, hole from the front %s\n", a ? "ok" : "WRONG",
                b ? "ok" : "WRONG", c ? "ok" : "WRONG");
    if (!(a && b && c))
        std::printf("  lengths: %.4f | %.4f | %.4f visible, %.4f hidden\n", plain.visible_length, drilled.visible_length,
                    drilled_front.visible_length, drilled_front.hidden_length);
    return a && b && c;
}

double median_ms(int runs, const std::function<void()> &f) {
    std::vector<double> t;
    for (int i = 0; i < runs; ++i) {
        const std::uint64_t start = cad::perf::now_ns();
        f();
        t.push_back(static_cast<double>(cad::perf::now_ns() - start) / 1e6);
    }
    std::sort(t.begin(), t.end());
    return t[t.size() / 2];
}

} // namespace

int main() {
    try {
        bool ok = check_by_hand();
        int good_parts = 0, total_parts = 0, checked = 0;
        std::printf("\n%-24s %-8s %8s %8s %8s\n", "Part", "view", "visible", "hidden", "errors");
        for (const Part &part : parts()) {
            int errors = 0;
            for (const ViewDirection &view : kViews) {
                const Drawing d = draw(part.shape, view);
                const Errors e = verify(part.shape, view, d);
                errors += e.total();
                checked += e.checked;
                std::printf("%-24s %-8s %8zu %8zu %8d", part.name, view.name, d.visible.size(), d.hidden.size(), e.total());
                if (e.total()) std::printf("  (%d drawn visible but hidden, %d drawn hidden but visible, %d missing)",
                                           e.wrongly_visible, e.wrongly_hidden, e.missing);
                std::printf("\n");
            }
            ++total_parts;
            good_parts += errors == 0;
        }
        std::printf("%d of %d parts correct in all views (%d points checked)\n\n", good_parts, total_parts, checked);

        const TopoDS_Shape plate = perforated_plate(14, 14);
        ShapeMap faces;
        TopExp::MapShapes(plate, TopAbs_FACE, faces);
        BRepMesh_IncrementalMesh(plate, 0.1);
        double slowest = 0;
        std::printf("Time for a part with %d faces:\n", faces.Extent());
        for (const ViewDirection &view : kViews) {
            const double exact = median_ms(3, [&] { HLRBRep_HLRToShape(compute(plate, view)).VCompound(); });
            const double preview = median_ms(3, [&] {
                Handle(HLRBRep_PolyAlgo) algo = new HLRBRep_PolyAlgo();
                algo->Load(plate);
                algo->Projector(HLRAlgo_Projector(gp_Ax2(gp::Origin(), view.to_viewer, view.right)));
                algo->Update();
                HLRBRep_PolyHLRToShape shapes;
                shapes.Update(algo);
                shapes.VCompound();
            });
            slowest = std::max(slowest, exact);
            std::printf("  %-8s exact %8.0f ms   preview %8.0f ms\n", view.name, exact, preview);
        }
        ok = ok && good_parts == total_parts && total_parts >= 10 && slowest < 2000;
        std::printf("\nS7 %s\n", ok ? "PASSED" : "FAILED");
        return ok ? 0 : 1;
    } catch (const Standard_Failure &e) {
        std::printf("OCCT error: %s\n\nS7 FAILED\n", e.what());
    }
    return 2;
}
