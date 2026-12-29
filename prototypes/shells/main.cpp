// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Can the kernel be trusted to hollow out a part (step 0 of M3.1, question 4)? 200 random parts are hollowed. Then thousands of random
// points decide whether the result is right: material is where the nearest closed wall is less than the thickness away, and nowhere else.
// The program itself can't afford that many points, so its own quicker check is tested here too: it must notice every wrong shell.
#include "error.hpp"
#include "geometry.hpp"
#include "naming.hpp"
#include "perf.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <numbers>
#include <random>
#include <thread>

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>

using namespace cad::geometry;
using cad::Vec3;

namespace {

constexpr double pi = std::numbers::pi;

struct Dice {
    std::mt19937 engine;
    double between(double lo, double hi) { return lo + (hi - lo) * (engine() / 4294967295.0); }
    int below(int n) { return static_cast<int>(engine() % static_cast<unsigned>(n)); }
};

struct Part {
    Shape shape;
    std::string what;
};

cad::sketch::Shape line(const std::string &name, double x0, double y0, double x1, double y1) { return {name, cad::sketch::Kind::Line, {x0, y0, x1, y1}}; }
Shape outline(const std::vector<std::pair<double, double>> &corners, double height) {
    std::vector<cad::sketch::Shape> lines;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto [x, y] = corners[i];
        const auto [u, v] = corners[(i + 1) % corners.size()];
        lines.push_back(line("l" + std::to_string(i), x, y, u, v));
    }
    return extrude(Frame{}, cad::sketch::find_profile(lines), 0, height, "extrude1", "sketch1");
}

Part random_part(Dice &dice) {
    const double w = dice.between(30, 90), d = dice.between(30, 70), h = dice.between(15, 50), r = dice.between(2, 9);
    const Shape box = make_box({0, 0, 0}, {w, d, h}, "box");
    const auto edge = [&](const Shape &s, const char *a, const char *b) { return edges_between(s, a, b); };
    const auto upright = [&](const Shape &s) {
        std::vector<cad::EdgeRef> out;
        for (const auto &[a, b] : {std::pair{"box/left", "box/front"}, {"box/left", "box/back"}, {"box/right", "box/front"}, {"box/right", "box/back"}})
            for (const auto &e : edge(s, a, b)) out.push_back(e);
        return out;
    };
    const auto boss = [&](double x, double y, double size, const std::string &name) { return make_cylinder({x, y, h}, {0, 0, 1}, size, dice.between(5, 20), name); };
    switch (dice.below(12)) {
    case 0: return {box, "box"};
    case 1: return {make_cylinder({0, 0, 0}, {0, 0, 1}, w, h, "cylinder"), "cylinder"};
    case 2: return {make_cone({0, 0, 0}, {0, 0, 1}, w, w * dice.between(0.4, 0.9), h, "cone"), "cone"};
    case 3: return {fillet(box, upright(box), r, "fillet1"), "box, 4 round edges"};
    case 4: {
        const Shape s = fillet(box, upright(box), r, "fillet1");
        std::vector<cad::EdgeRef> low = edges_of(s, "box/bottom");
        return {fillet(s, low, r * dice.between(0.3, 0.8), "fillet2"), "box, round below"};
    }
    case 5: return {chamfer(box, upright(box), {r, 0, 0, ""}, "chamfer1"), "box, 4 bevels"};
    case 6: return {outline({{0, 0}, {w, 0}, {w, d * 0.45}, {w * 0.4, d * 0.45}, {w * 0.4, d}, {0, d}}, h), "L-shape"};
    case 7: return {outline({{0, 0}, {w, 0}, {w * 0.9, d}, {w * 0.5, d * 1.2}, {w * 0.1, d}}, h), "five corners"};
    case 8: return {join(box, boss(w * 0.4, d * 0.5, dice.between(10, 20), "boss")), "box with a boss"};
    case 9: return {cut(box, {make_cylinder({w * 0.5, d * 0.5, -1}, {0, 0, 1}, dice.between(5, 15), h + 2, "hole")}).shape, "box with a hole"};
    case 10: return {cut(box, {make_box({w * 0.3, d * 0.3, h * 0.6}, {w * 0.4, d * 0.4, h}, "pocket")}).shape, "box with a pocket"};
    default: {
        Shape s = fillet(box, upright(box), r, "fillet1");
        int k = 0;
        for (const double x : {w * 0.25, w * 0.75})
            for (const double y : {d * 0.25, d * 0.75}) s = join(s, make_cylinder({x, y, h}, {0, 0, 1}, std::min(w, d) * 0.25, 12, "boss" + std::to_string(++k)));
        return {s, "rounded box, 4 bosses"};
    }
    }
}

bool is_flat(const TopoDS_Face &f) { return BRepAdaptor_Surface(f).GetType() == GeomAbs_Plane; }
double area_of(const TopoDS_Shape &s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}
double volume_of(const TopoDS_Shape &s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

// An edge and the two faces that meet there.
struct Rim {
    TopoDS_Edge edge;
    TopoDS_Face a, b;
    gp_Dir out_a, out_b;  // pointing out of the part, in the middle of the edge
    double inwards = 0;   // above 0: a corner that goes inwards, as in a pocket. Below 0: as on a box
    bool smooth = false;
};

gp_Dir outside(const TopoDS_Face &face, const TopoDS_Edge &edge, gp_Dir &along) {
    double first, last;
    const Handle(Geom2d_Curve) curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
    const gp_Pnt2d p = curve->Value((first + last) / 2);
    gp_Pnt at;
    gp_Vec du, dv;
    BRepAdaptor_Surface(face).D1(p.X(), p.Y(), at, du, dv);
    gp_Vec2d step;
    gp_Pnt2d unused;
    curve->D1((first + last) / 2, unused, step);
    along = gp_Dir(du * step.X() + dv * step.Y());
    if (edge.Orientation() == TopAbs_REVERSED) along.Reverse();
    gp_Dir n(du.Crossed(dv));
    return face.Orientation() == TopAbs_REVERSED ? n.Reversed() : n;
}

std::vector<Rim> rims(const TopoDS_Shape &solid) {
    std::vector<Rim> out;
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        if (faces(i).Size() != 2 || BRep_Tool::Degenerated(TopoDS::Edge(faces.FindKey(i)))) continue;
        Rim rim{TopoDS::Edge(faces.FindKey(i)), TopoDS::Face(faces(i).First()), TopoDS::Face(faces(i).Last()), {}, {}, 0, false};
        if (rim.a.IsSame(rim.b)) continue; // the seam of a round face
        gp_Dir along, unused;
        for (TopExp_Explorer it(rim.a, TopAbs_EDGE); it.More(); it.Next()) // with its direction in this face
            if (it.Current().IsSame(rim.edge)) rim.out_a = outside(rim.a, TopoDS::Edge(it.Current()), along);
        rim.out_b = outside(rim.b, rim.edge, unused);
        // From the edge into the first face. If that leads out of the second one, the corner goes inwards.
        rim.inwards = gp_Vec(rim.out_a).Crossed(gp_Vec(along)).Dot(gp_Vec(rim.out_b));
        rim.smooth = rim.out_a.Angle(rim.out_b) < 0.02;
        out.push_back(rim);
    }
    return out;
}

struct Job {
    TopoDS_Shape before;
    TopoDS_Compound walls; // the faces that stay closed
    NCollection_List<TopoDS_Shape> open;
    double thickness = 0;
    bool sharp = true; // inner corners where the outside goes inwards: sharp, or round
    TopoDS_Compound unclear; // edges near which more than the nearest wall counts: corners that go inwards, and slanted walls beside openings
    bool any_unclear = false;

    bool is_open(const TopoDS_Shape &face) const {
        for (const TopoDS_Shape &f : open)
            if (f.IsSame(face)) return true;
        return false;
    }
};

// What can be said before trying. These are texts for the user, so that a failure is not a surprise.
enum Reason { None, Smooth, Loose, TooThick, Reasons };
const char *reason_text[] = {"no reason against it", "an opened face goes over smoothly into a wall", "a wall would hang in the air", "the wall is thicker than a rounding"};

Reason reason_against(const Job &job, const std::vector<Rim> &edges) {
    std::vector<TopoDS_Face> walls;
    for (TopExp_Explorer it(job.walls, TopAbs_FACE); it.More(); it.Next()) walls.push_back(TopoDS::Face(it.Current()));
    std::vector<std::size_t> group(walls.size());
    for (std::size_t i = 0; i < group.size(); ++i) group[i] = i;
    const auto number = [&](const TopoDS_Face &f) { return static_cast<std::size_t>(std::find_if(walls.begin(), walls.end(), [&](const TopoDS_Face &w) { return w.IsSame(f); }) - walls.begin()); };
    for (const Rim &rim : edges) {
        const bool a = job.is_open(rim.a), b = job.is_open(rim.b);
        if (a != b && rim.smooth) return Smooth;
        if (a || b) continue;
        const std::size_t x = group[number(rim.a)], y = group[number(rim.b)];
        for (std::size_t &g : group)
            if (g == x) g = y;
    }
    for (const std::size_t g : group)
        if (g != group[0]) return Loose;
    for (const TopoDS_Face &face : walls) {
        const BRepAdaptor_Surface s(face);
        double radius = 1e9;
        gp_Pnt centre;
        gp_Dir axis;
        double u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const gp_Pnt p = s.Value((u0 + u1) / 2, (v0 + v1) / 2);
        if (s.GetType() == GeomAbs_Cylinder) radius = s.Cylinder().Radius(), centre = s.Cylinder().Location(), axis = s.Cylinder().Axis().Direction();
        else if (s.GetType() == GeomAbs_Torus) {
            radius = s.Torus().MinorRadius(), axis = s.Torus().Axis().Direction();
            const gp_Vec from(s.Torus().Location(), p);
            const gp_Vec flat = from - gp_Vec(axis) * from.Dot(gp_Vec(axis));
            centre = s.Torus().Location().Translated(flat.Normalized() * s.Torus().MajorRadius());
            axis = gp_Dir(flat.Crossed(gp_Vec(axis)));
        } else continue;
        gp_Vec du, dv;
        gp_Pnt unused;
        s.D1((u0 + u1) / 2, (v0 + v1) / 2, unused, du, dv);
        gp_Vec n = du.Crossed(dv);
        if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
        gp_Vec from(centre, p);
        from -= gp_Vec(axis) * from.Dot(gp_Vec(axis));
        if (n.Dot(from) > 0 && radius <= job.thickness + 1e-6) return TooThick; // rounded outwards
    }
    return None;
}

void find_unclear(Job &job, const std::vector<Rim> &edges) {
    BRep_Builder().MakeCompound(job.unclear);
    for (const Rim &rim : edges) {
        const bool a = job.is_open(rim.a), b = job.is_open(rim.b);
        if (a == b ? !a && rim.inwards > 1e-6 && !rim.smooth : std::abs(rim.out_a.Dot(rim.out_b)) > 1e-6) BRep_Builder().Add(job.unclear, rim.edge), job.any_unclear = true;
    }
}

Job make_job(const TopoDS_Shape &solid, Dice &dice) {
    Job job;
    job.before = solid;
    std::vector<TopoDS_Face> flat;
    for (TopExp_Explorer it(solid, TopAbs_FACE); it.More(); it.Next())
        if (is_flat(TopoDS::Face(it.Current()))) flat.push_back(TopoDS::Face(it.Current()));
    std::stable_sort(flat.begin(), flat.end(), [](const TopoDS_Face &a, const TopoDS_Face &b) { return area_of(a) > area_of(b) + 1e-6; });
    const int wanted = flat.empty() ? 0 : dice.below(4) == 0 ? 2 : 1;
    std::vector<TopoDS_Face> open;
    for (int i = 0; i < wanted; ++i) open.push_back(flat[static_cast<std::size_t>(dice.below(std::min(4, static_cast<int>(flat.size()))))]);
    BRep_Builder().MakeCompound(job.walls);
    for (TopExp_Explorer it(solid, TopAbs_FACE); it.More(); it.Next()) {
        const bool opened = std::any_of(open.begin(), open.end(), [&](const TopoDS_Face &f) { return f.IsSame(it.Current()); });
        if (opened) job.open.Append(it.Current());
        else BRep_Builder().Add(job.walls, it.Current());
    }
    job.thickness = dice.between(0.8, 5);
    find_unclear(job, rims(solid));
    return job;
}

TopoDS_Shape shell(const Job &job) {
    BRepOffsetAPI_MakeThickSolid maker;
    maker.MakeThickSolidByJoin(job.before, job.open, -job.thickness, 1e-4, BRepOffset_Skin, false, false, job.sharp ? GeomAbs_Intersection : GeomAbs_Arc);
    return maker.IsDone() ? maker.Shape() : TopoDS_Shape();
}

// What a point says about the result.
enum class Says { Right, Wrong, Nothing };
class Judge {
public:
    Judge(const Job &job, const TopoDS_Shape &after) : job_(job), before_(job.before), after_(after) {}
    Says ask(const gp_Pnt &p) {
        before_.Perform(p, 1e-5);
        after_.Perform(p, 1e-5);
        if (before_.State() == TopAbs_ON || after_.State() == TopAbs_ON) return Says::Nothing;
        const bool material = after_.State() == TopAbs_IN;
        if (before_.State() == TopAbs_OUT) return material ? Says::Wrong : Says::Right;
        BRepExtrema_DistShapeShape far(BRepBuilderAPI_MakeVertex(p).Vertex(), job_.walls);
        if (!far.IsDone() || far.NbSolution() == 0) return Says::Nothing;
        const double d = far.Value();
        if (std::abs(d - job_.thickness) < 1e-3) return Says::Nothing;
        if (d < job_.thickness) return material ? Says::Right : Says::Wrong;
        // Near a corner that goes inwards, a sharp wall is thicker than this. Beside an opening, a slanted wall goes on.
        for (int i = 1; i <= far.NbSolution(); ++i)
            if (far.SupportTypeShape2(i) != BRepExtrema_IsInFace) return Says::Nothing;
        if (material && job_.any_unclear && BRepExtrema_DistShapeShape(BRepBuilderAPI_MakeVertex(p).Vertex(), job_.unclear).Value() < 3 * job_.thickness) return Says::Nothing;
        return material ? Says::Wrong : Says::Right;
    }

private:
    const Job &job_;
    BRepClass3d_SolidClassifier before_, after_;
};

// The check that the program could use: a closed, valid, smaller solid, and a few points beside every face.
bool accept(const Job &job, const TopoDS_Shape &after, std::string &why) {
    const auto no = [&](const char *text) {
        why = text;
        return false;
    };
    if (after.IsNull()) return no("nothing");
    int solids = 0;
    for (TopExp_Explorer it(after, TopAbs_SOLID); it.More(); it.Next()) ++solids;
    if (solids != 1) return no("not one solid");
    if (!BRepCheck_Analyzer(after).IsValid()) return no("not valid");
    for (TopExp_Explorer it(after, TopAbs_SHELL); it.More(); it.Next())
        if (!BRep_Tool::IsClosed(TopoDS::Shell(it.Current()))) return no("not closed");
    const double volume = volume_of(after), whole = volume_of(job.before);
    if (!(volume > 0 && volume < whole * (1 - 1e-9))) return no("not smaller");
    Judge judge(job, after);
    int told = 0;
    std::mt19937 engine(1);
    const auto random = [&] { return engine() / 4294967296.0; };
    // Beside a face of the result, one side is material and the other is not. Under a wall of the part, the material ends at the thickness.
    const double t = job.thickness;
    for (const auto &[shape, depths] : {std::pair{after, std::pair{-0.02, 0.02}}, std::pair{job.before, std::pair{-t * 0.98, -t * 1.02}}})
        for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
            const TopoDS_Face face = TopoDS::Face(it.Current());
            BRepAdaptor_Surface surface(face);
            double u0, u1, v0, v1;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            int points = 0;
            for (int i = 0; i < 60 && points < 6; ++i) {
                const double u = u0 + (u1 - u0) * random(), v = v0 + (v1 - v0) * random();
                if (BRepClass_FaceClassifier(face, gp_Pnt2d(u, v), 1e-7).State() != TopAbs_IN) continue;
                BRepLProp_SLProps here(surface, u, v, 1, 1e-9);
                if (!here.IsNormalDefined()) continue;
                ++points;
                const gp_Vec n(here.Normal());
                for (const double far : {depths.first, depths.second}) {
                    const Says says = judge.ask(here.Value().Translated(n * far));
                    if (says == Says::Wrong) return no("a point is wrong");
                    told += says == Says::Right;
                }
            }
        }
    return told > 0 || no("no point says anything");
}

struct Tally {
    std::atomic<int> right{0}, right_refused{0}, wrong_noticed{0}, wrong_accepted{0}, nothing{0};
};

bool speed() {
    Shape s = make_box({0, 0, 0}, {100, 60, 30}, "box");
    std::vector<cad::EdgeRef> edges;
    for (const auto &[a, b] : {std::pair{"box/left", "box/front"}, {"box/left", "box/back"}, {"box/right", "box/front"}, {"box/right", "box/back"}})
        for (const auto &e : edges_between(s, a, b)) edges.push_back(e);
    s = fillet(s, edges, 8, "fillet1");
    int k = 0;
    for (const double x : {20.0, 80.0})
        for (const double y : {15.0, 45.0}) s = join(s, make_cylinder({x, y, 30}, {0, 0, 1}, 12, 10, "boss" + std::to_string(++k)));
    Job job;
    job.before = s.get().shape, job.thickness = 2;
    BRep_Builder().MakeCompound(job.walls);
    for (TopExp_Explorer it(job.before, TopAbs_FACE); it.More(); it.Next())
        if (s.get().names.at(it.Current()) == "box/bottom") job.open.Append(it.Current());
        else BRep_Builder().Add(job.walls, it.Current());
    find_unclear(job, rims(job.before));
    std::vector<double> make, check;
    bool good = true;
    for (int i = 0; i < 15; ++i) {
        auto start = cad::perf::now_ns();
        const TopoDS_Shape after = shell(job);
        make.push_back(static_cast<double>(cad::perf::now_ns() - start) / 1e6), start = cad::perf::now_ns();
        std::string why;
        good &= accept(job, after, why);
        check.push_back(static_cast<double>(cad::perf::now_ns() - start) / 1e6);
    }
    std::sort(make.begin(), make.end()), std::sort(check.begin(), check.end());
    std::printf("Speed: rounded box with 4 bosses: %.1f ms to make, %.1f ms to check (limit 500 ms together)%s\n", make[7], check[7], good ? "" : ", but it is wrong");
    return good && make[7] + check[7] < 500;
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 1 && std::strcmp(argv[1], "speed") == 0) return speed() ? 0 : 1;
    const int first = argc > 1 ? std::atoi(argv[1]) : 1, last = argc > 1 ? first : 200, points = 1500;
    const unsigned workers = std::clamp(std::thread::hardware_concurrency(), 1u, 12u);
    std::atomic<int> next{first}, done{0};
    std::vector<std::atomic<long long>> since(workers);
    std::vector<std::atomic<int>> busy(workers);
    Tally tally[2][Reasons]; // round and sharp
    std::mutex print;
    const auto seconds = [] { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < workers; ++t)
        threads.emplace_back([&, t] {
            for (int seed; (seed = next++) <= last; ++done) {
                busy[t] = seed, since[t] = seconds();
                Dice dice{std::mt19937(static_cast<unsigned>(seed))};
                Part part;
                try {
                    part = random_part(dice);
                } catch (const cad::Error &) { // such as a fillet that does not fit
                    part = {make_box({0, 0, 0}, {40, 30, 20}, "box"), "box"};
                }
                Job job = make_job(part.shape.get().shape, dice);
                const Reason reason = reason_against(job, rims(job.before));
                for (const bool sharp : {false, true}) {
                    job.sharp = sharp;
                    TopoDS_Shape after;
                    std::string why = "nothing";
                    try {
                        after = shell(job);
                    } catch (const Standard_Failure &) {
                    }
                    Tally &count = tally[sharp][reason];
                    if (after.IsNull()) {
                        ++count.nothing;
                        if (reason != None && argc == 1) continue;
                        for (const TopoDS_Shape &f : job.open) std::printf("  open: %s\n", part.shape.get().names.at(f).c_str());
                        std::printf("%4d %s, %.2f mm, %s: nothing\n", seed, part.what.c_str(), job.thickness, sharp ? "sharp" : "round");
                        continue;
                    }
                    bool accepted = false, right = true;
                    int told = 0, bad = 0;
                    try {
                        accepted = accept(job, after, why);
                        Judge judge(job, after);
                        Bnd_Box box;
                        BRepBndLib::Add(job.before, box);
                        box.Enlarge(1);
                        double x0, y0, z0, x1, y1, z1;
                        box.Get(x0, y0, z0, x1, y1, z1);
                        for (int i = 0; i < points; ++i) {
                            const Says says = judge.ask(gp_Pnt(dice.between(x0, x1), dice.between(y0, y1), dice.between(z0, z1)));
                            told += says != Says::Nothing, bad += says == Says::Wrong;
                        }
                        right = bad == 0;
                    } catch (const Standard_Failure &e) {
                        right = false, why = e.what();
                    }
                    ++(right ? accepted ? count.right : count.right_refused : accepted ? count.wrong_accepted : count.wrong_noticed);
                    if (argc > 1 || right != accepted || (!right && reason == None)) {
                        const std::lock_guard lock(print);
                        for (const TopoDS_Shape &f : job.open) std::printf("  open: %s", part.shape.get().names.at(f).c_str());
                        std::printf("  volume %.1f -> %.1f\n", volume_of(job.before), volume_of(after));
                        std::printf("%4d %-22s %d open, %.2f mm, %s: %d of %d points wrong, %s%s\n", seed, part.what.c_str(), static_cast<int>(job.open.Size()), job.thickness, sharp ? "sharp" : "round", bad, told,
                                    accepted ? "accepted" : "refused: ", accepted ? "" : why.c_str());
                    }
                }
            }
        });
    while (done < last - first + 1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        for (unsigned t = 0; t < workers; ++t)
            if (busy[t] && next <= last + static_cast<int>(workers) && since[t] && seconds() - since[t] > 40) {
                std::printf("Part %d takes more than 40 s\n", busy[t].load());
                std::fflush(stdout);
                std::_Exit(3);
            }
    }
    for (std::thread &t : threads) t.join();
    bool good = true;
    std::printf("\n%-7s %-48s %6s %18s %15s %17s %10s\n", "Corners", "Before trying", "right", "right, but refused", "wrong, noticed", "WRONG, UNNOTICED", "no result");
    for (const int sharp : {0, 1})
        for (int reason = 0; reason < Reasons; ++reason) {
            const Tally &c = tally[sharp][reason];
            const int all = c.right + c.right_refused + c.wrong_noticed + c.wrong_accepted + c.nothing;
            if (!all) continue;
            std::printf("%-7s %-48s %6d %18d %15d %17d %10d\n", sharp ? "sharp" : "round", reason_text[reason], c.right.load(), c.right_refused.load(), c.wrong_noticed.load(), c.wrong_accepted.load(), c.nothing.load());
            good &= c.wrong_accepted == 0;
            if (sharp && reason == None && argc == 1) good &= c.right >= 0.8 * all; // of those that should work
        }
    std::printf("\nShells %s\n", good ? "PASSED" : "FAILED");
    return good ? 0 : 1;
}
