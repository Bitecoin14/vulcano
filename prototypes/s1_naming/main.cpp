// SPDX-License-Identifier: LGPL-2.1-or-later
//
// S1: does a fillet stay on the right edge when an earlier sketch changes?
//
// Expected positions are written by hand or tracked by the test itself, never taken from the naming code.
// Every case is also run with plain edge numbers, to show what happens without stable names.
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <random>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>

using namespace cad;
using naming::NamedShape;
using naming::Status;

namespace {

// ---- A tiny sketch: a closed loop of lines. Line i runs from point i to point i+1.
struct Sketch {
    struct Line {
        std::string id;
        double x, y; // start point
    };
    std::vector<Line> lines;
    int next = 100;

    std::size_t at(const std::string &id) const {
        const auto it = std::find_if(lines.begin(), lines.end(), [&](const Line &l) { return l.id == id; });
        if (it == lines.end()) throw std::runtime_error("no line " + id);
        return static_cast<std::size_t>(it - lines.begin());
    }
    const Line &after(std::size_t i) const { return lines[(i + 1) % lines.size()]; }

    void move_start(const std::string &id, double x, double y) { lines[at(id)].x = x, lines[at(id)].y = y; }

    // Replaces the corner where `id` starts by a new line, as "cut this corner off" would.
    std::string cut_corner(const std::string &id, double x1, double y1, double x2, double y2) {
        const std::size_t i = at(id);
        const std::string added = "l" + std::to_string(next++);
        lines[i].x = x2, lines[i].y = y2;
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(i), {added, x1, y1});
        return added;
    }
    // Splits a line in two. The pieces remember their parent: l1 becomes l1.1 and l1.2.
    void split(const std::string &id, double t) {
        const std::size_t i = at(id);
        const Line a = lines[i], b = after(i);
        lines[i].id = id + ".1";
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(i + 1),
                     {id + ".2", a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)});
    }
    void unsplit(const std::string &id) {
        lines[at(id + ".1")].id = id;
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at(id + ".2")));
    }
    // Deletes a line; the one before it is stretched to meet the next.
    void remove(const std::string &id) { lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at(id))); }
    void rotate(int n) { std::rotate(lines.begin(), lines.begin() + n, lines.end()); }
    // Same lines, drawn the other way round.
    void reverse() {
        std::vector<Line> out;
        for (std::size_t i = lines.size(); i-- > 0;) out.push_back({lines[i].id, after(i).x, after(i).y});
        lines = out;
    }
};

Sketch rectangle() { return {{{"l1", 0, 0}, {"l2", 100, 0}, {"l3", 100, 60}, {"l4", 0, 60}}}; }

struct Hole {
    std::string id;
    double x, y, r;
};
struct Slot { // a box-shaped cut through the full height
    std::string id;
    double x0, y0, x1, y1;
};

struct Model {
    Sketch sketch = rectangle();
    double height = 20;
    std::vector<Slot> slots;
    std::vector<Hole> holes;
};

NamedShape extrude(const Sketch &sketch, double height) {
    perf::Zone zone(perf::Subsystem::Geometry, 1);
    std::vector<TopoDS_Vertex> v;
    for (const auto &l : sketch.lines) v.push_back(BRepBuilderAPI_MakeVertex(gp_Pnt(l.x, l.y, 0)));
    BRepBuilderAPI_MakeWire wire;
    std::vector<TopoDS_Edge> edges;
    for (std::size_t i = 0; i < v.size(); ++i) {
        wire.Add(BRepBuilderAPI_MakeEdge(v[i], v[(i + 1) % v.size()]));
        edges.push_back(wire.Edge());
    }
    BRepPrimAPI_MakePrism prism(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), gp_Vec(0, 0, height));
    NamedShape out{prism.Shape(), {}};
    for (std::size_t i = 0; i < edges.size(); ++i)
        for (const TopoDS_Shape &face : prism.Generated(edges[i]))
            out.names.emplace(face, "extrude1/side(sketch1/" + sketch.lines[i].id + ")");
    out.names.emplace(prism.FirstShape(), "extrude1/bottom");
    out.names.emplace(prism.LastShape(), "extrude1/top");
    return out;
}

NamedShape cut(const NamedShape &base, const NamedShape &tool, const std::string &feature) {
    perf::Zone zone(perf::Subsystem::Boolean, 2);
    BRepAlgoAPI_Cut op(base.shape, tool.shape);
    if (!op.IsDone()) throw std::runtime_error("cut failed");
    return {op.Shape(), naming::carry_names(op, {{base, ""}, {tool, feature + "/"}})};
}

NamedShape build(const Model &m) {
    NamedShape s = extrude(m.sketch, m.height);
    for (const Slot &slot : m.slots) {
        BRepPrimAPI_MakeBox box(gp_Pnt(slot.x0, slot.y0, -1), gp_Pnt(slot.x1, slot.y1, m.height + 1));
        NamedShape tool{box.Shape(), {}};
        tool.names = {{box.LeftFace(), "y0"}, {box.RightFace(), "y1"}, {box.BackFace(), "x0"},
                      {box.FrontFace(), "x1"}, {box.TopFace(), "top"}, {box.BottomFace(), "bottom"}};
        s = cut(s, tool, slot.id);
    }
    for (const Hole &hole : m.holes) {
        BRepPrimAPI_MakeCylinder cylinder(gp_Ax2(gp_Pnt(hole.x, hole.y, -1), gp::DZ()), hole.r, m.height + 2);
        NamedShape tool{cylinder.Shape(), {}};
        BRepPrim_Cylinder &parts = cylinder.Cylinder();
        tool.names = {{parts.LateralFace(), "wall"}, {parts.TopFace(), "top"}, {parts.BottomFace(), "bottom"}};
        s = cut(s, tool, hole.id);
    }
    return s;
}

ShapeMap edges_of(const TopoDS_Shape &shape) {
    ShapeMap map;
    TopExp::MapShapes(shape, TopAbs_EDGE, map);
    return map;
}

int find_edge(const ShapeMap &edges, const gp_Pnt &p) {
    for (int i = 1; i <= edges.Extent(); ++i)
        if (naming::edge_position(TopoDS::Edge(edges(i))).Distance(p) < 1e-6) return i;
    return 0;
}

double volume(const TopoDS_Shape &shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

bool same_places(const std::vector<TopoDS_Edge> &edges, const std::vector<gp_Pnt> &expected) {
    return edges.size() == expected.size() && std::all_of(expected.begin(), expected.end(), [&](const gp_Pnt &p) {
        return std::any_of(edges.begin(), edges.end(),
                           [&](const TopoDS_Edge &e) { return naming::edge_position(e).Distance(p) < 1e-6; });
    });
}

// Applies the fillet and checks that the solid is valid and lost or gained a plausible amount of material.
bool fillet_works(const TopoDS_Shape &shape, const std::vector<TopoDS_Edge> &edges) {
    perf::Zone zone(perf::Subsystem::Fillet, 3);
    try {
        BRepFilletAPI_MakeFillet fillet(shape);
        for (const TopoDS_Edge &e : edges) fillet.Add(2.0, e);
        fillet.Build();
        if (!fillet.IsDone() || !BRepCheck_Analyzer(fillet.Shape()).IsValid()) return false;
        const double change = std::abs(volume(fillet.Shape()) - volume(shape));
        return change > 0.1 && change < 0.05 * volume(shape);
    } catch (const Standard_Failure &) {
        return false;
    }
}

struct Case {
    std::string name;
    Model before;
    gp_Pnt pick;
    std::function<void(Model &)> edit;
    Status status;
    std::vector<gp_Pnt> expected; // for Found and Split
};

std::vector<Case> cases() {
    const gp_Pnt corner(100, 60, 10); // vertical edge between l2 and l3
    const gp_Pnt front(50, 0, 20);    // top edge along l1
    const Model plain;
    Model five = plain;
    five.sketch.lines.push_back({"l5", -20, 30});
    Model slot = plain;
    slot.slots = {{"slot1", 40, -5, 60, 10}};
    Model two_slots = slot;
    two_slots.slots.push_back({"slot2", 75, -5, 85, 10});
    Model hole = plain;
    hole.holes = {{"hole1", 30, 30, 8}, {"hole2", 70, 30, 8}};
    // A comb: the teeth's sides are sketch lines, and a groove across them makes several similar edges.
    Model comb;
    comb.sketch.lines = {{"l1", 0, 0},   {"l2", 100, 0}, {"l3", 100, 60}, {"a1", 80, 60}, {"a2", 80, 30}, {"a3", 60, 30},
                         {"a4", 60, 60}, {"a5", 40, 60}, {"a6", 40, 30},  {"a7", 20, 30}, {"a8", 20, 60}, {"l4", 0, 60}};
    comb.slots = {{"slot1", -5, 40, 105, 45}};
    const auto redraw_teeth = [](Model &m, double dx) {
        for (auto &l : m.sketch.lines)
            if (l.id[0] == 'a') l.id[0] = 'b', l.x += dx;
    };
    Model split = plain;
    split.sketch.split("l1", 0.5);

    using V = std::vector<gp_Pnt>;
    return {
        // Adding, removing and moving lines
        {"resize: move two corners", plain, corner,
         [](Model &m) { m.sketch.move_start("l2", 140, 0), m.sketch.move_start("l3", 140, 60); }, Status::Found, V{{140, 60, 10}}},
        {"add a line at another corner", plain, corner,
         [](Model &m) { m.sketch.cut_corner("l1", 0, 15, 15, 0); }, Status::Found, V{{100, 60, 10}}},
        {"add lines at three other corners", plain, corner,
         [](Model &m) {
             m.sketch.cut_corner("l1", 0, 15, 15, 0), m.sketch.cut_corner("l2", 85, 0, 100, 15);
             m.sketch.cut_corner("l4", 15, 60, 0, 45);
         }, Status::Found, V{{100, 60, 10}}},
        {"remove a line elsewhere", five, corner, [](Model &m) { m.sketch.remove("l5"); }, Status::Found, V{{100, 60, 10}}},
        // l5 runs from (-20,30) to (0,0). The edge at (0,60) joins l3 and l4, which both stay; the edge at (-20,30) joins l4 and l5.
        {"remove the line after the edge's lines", five, {0, 60, 10}, [](Model &m) { m.sketch.remove("l5"); }, Status::Found, V{{0, 60, 10}}},
        {"remove a line that forms the edge", five, {-20, 30, 10}, [](Model &m) { m.sketch.remove("l5"); }, Status::Lost, {}},
        {"change the height", plain, {100, 30, 20}, [](Model &m) { m.height = 35; }, Status::Found, V{{100, 30, 35}}},
        // Splitting and joining lines
        {"split a line: edge at its end", plain, {100, 0, 10}, [](Model &m) { m.sketch.split("l1", 0.5); }, Status::Found, V{{100, 0, 10}}},
        {"split a line: edge along it", plain, front, [](Model &m) { m.sketch.split("l1", 0.5); }, Status::Split, V{{25, 0, 20}, {75, 0, 20}}},
        {"split a line twice", plain, front,
         [](Model &m) { m.sketch.split("l1", 0.5), m.sketch.split("l1.1", 0.5); }, Status::Split, V{{12.5, 0, 20}, {37.5, 0, 20}, {75, 0, 20}}},
        {"join a split line again", split, {25, 0, 20}, [](Model &m) { m.sketch.unsplit("l1"); }, Status::Found, V{{50, 0, 20}}},
        // Same shape, drawn differently
        {"start the sketch at another corner", plain, corner, [](Model &m) { m.sketch.rotate(2); }, Status::Found, V{{100, 60, 10}}},
        {"draw the sketch the other way round", plain, corner, [](Model &m) { m.sketch.reverse(); }, Status::Found, V{{100, 60, 10}}},
        // Cuts
        {"add a hole elsewhere", plain, corner, [](Model &m) { m.holes = {{"hole1", 30, 30, 8}}; }, Status::Found, V{{100, 60, 10}}},
        {"a hole cuts the edge in two", plain, front, [](Model &m) { m.holes = {{"hole1", 50, 0, 10}}; }, Status::Split, V{{20, 0, 20}, {80, 0, 20}}},
        {"move the slot beside the edge", slot, {20, 0, 20},
         [](Model &m) { m.slots[0].x0 = 50, m.slots[0].x1 = 70; }, Status::Found, V{{25, 0, 20}}},
        {"remove the slot beside the edge", slot, {20, 0, 20}, [](Model &m) { m.slots.clear(); }, Status::Found, V{{50, 0, 20}}},
        {"add a second slot", slot, {20, 0, 20}, [](Model &m) { m.slots.push_back({"slot2", 75, -5, 85, 10}); }, Status::Found, V{{20, 0, 20}}},
        {"edge between two moving slots", two_slots, {67.5, 0, 20},
         [](Model &m) { m.slots[0] = {"slot1", 20, -5, 30, 10}, m.slots[1] = {"slot2", 50, -5, 60, 10}; }, Status::Found, V{{40, 0, 20}}},
        {"move and enlarge a hole: its rim", hole, {70, 30, 20}, [](Model &m) { m.holes[1] = {"hole2", 60, 35, 12}; }, Status::Found, V{{60, 35, 20}}},
        {"delete the first of two holes", hole, {70, 30, 20}, [](Model &m) { m.holes.erase(m.holes.begin()); }, Status::Found, V{{70, 30, 20}}},
        // The edge is gone: this must be reported
        {"cut off the filleted corner", plain, corner, [](Model &m) { m.sketch.cut_corner("l3", 100, 40, 80, 60); }, Status::Lost, {}},
        {"delete a line that forms the edge", plain, corner, [](Model &m) { m.sketch.remove("l3"); }, Status::Lost, {}},
        {"a slot removes the edge completely", plain, corner, [](Model &m) { m.slots = {{"slot1", 80, 40, 110, 70}}; }, Status::Lost, {}},
        {"delete the hole that owns the edge", hole, {70, 30, 20}, [](Model &m) { m.holes.pop_back(); }, Status::Lost, {}},
        // Teeth deleted and drawn again: nothing links old and new lines
        {"redraw similar teeth elsewhere", comb, {50, 45, 20}, [=](Model &m) { redraw_teeth(m, 3); }, Status::Ambiguous, {}},
        {"redraw identical teeth in place", comb, {50, 45, 20}, [=](Model &m) { redraw_teeth(m, 0); }, Status::Found, V{{50, 45, 20}}},
        // Everything at once
        {"many changes together", plain, corner,
         [](Model &m) {
             m.sketch.cut_corner("l1", 0, 15, 15, 0), m.sketch.split("l2", 0.4), m.sketch.move_start("l3", 130, 80);
             m.sketch.rotate(3), m.height = 30, m.holes = {{"hole1", 50, 30, 8}}, m.slots = {{"slot1", 40, -5, 60, 10}};
         }, Status::Found, V{{130, 80, 15}}},
    };
}

bool run_cases() {
    int passed = 0, silent_errors = 0, number_ok = 0, number_wrong = 0, total = 0;
    std::printf("%-40s %-10s %-10s %-7s %s\n", "Case", "expected", "result", "", "with edge numbers");
    for (const Case &c : cases()) {
        ++total;
        const NamedShape before = build(c.before);
        const auto edges = edges_of(before.shape);
        const int index = find_edge(edges, c.pick);
        if (!index) {
            std::printf("%-40s TEST ERROR: no edge at the picked position\n", c.name.c_str());
            continue;
        }
        const cad::EdgeRef ref = naming::make_ref(before, TopoDS::Edge(edges(index)));
        Model edited = c.before;
        c.edit(edited);
        const NamedShape after = build(edited);
        const naming::Resolution r = naming::resolve(ref, after);

        const bool usable = r.status == Status::Found || r.status == Status::Split;
        bool ok = r.status == c.status && naming::count_unnamed(before) == 0 && naming::count_unnamed(after) == 0;
        if (usable) {
            const bool right_place = same_places(r.edges, c.expected);
            silent_errors += !right_place;
            ok = ok && right_place && fillet_works(after.shape, r.edges);
        }
        passed += ok;

        // The same edit with a plain edge number, as in a design without stable names.
        const auto new_edges = edges_of(after.shape);
        const bool in_range = index <= new_edges.Extent();
        const bool number_right = in_range && same_places({TopoDS::Edge(new_edges(index))}, c.expected);
        number_ok += number_right;
        number_wrong += in_range && !number_right;
        std::printf("%-40s %-10s %-10s %-7s %s\n", c.name.c_str(), naming::to_string(c.status), naming::to_string(r.status),
                    ok ? "ok" : "FAILED", number_right ? "right" : in_range ? "WRONG EDGE" : "missing");
    }
    std::printf("\nStable names: %d of %d correct, %d silently wrong.\n", passed, total, silent_errors);
    std::printf("Edge numbers: %d of %d correct, %d silently wrong.\n\n", number_ok, total, number_wrong);
    return passed == total && total >= 20 && silent_errors == 0;
}

// Random edits to a random polygon. The test itself tracks where every edge should be.
bool run_random(int rounds) {
    std::mt19937 rng(20261228);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(rng() % n); };
    int checks = 0, wrong = 0, not_found = 0, false_alarm = 0;
    for (int round = 0; round < rounds; ++round) {
        // A convex polygon stays valid under all the edits below.
        const int n = 5 + static_cast<int>(pick(5));
        Model m;
        m.sketch.lines.clear();
        for (int i = 0; i < n; ++i) {
            const double a = 2 * M_PI * i / n;
            m.sketch.lines.push_back({"l" + std::to_string(i), 80 * std::cos(a), 80 * std::sin(a)});
        }
        const NamedShape before = build(m);
        const auto edges = edges_of(before.shape);

        std::map<std::string, cad::EdgeRef> refs; // vertical edge at the start of each line, keyed "previous|line"
        for (std::size_t i = 0; i < m.sketch.lines.size(); ++i) {
            const auto &l = m.sketch.lines[i];
            const auto &p = m.sketch.lines[(i + m.sketch.lines.size() - 1) % m.sketch.lines.size()];
            refs[p.id + "|" + l.id] = naming::make_ref(before, TopoDS::Edge(edges(find_edge(edges, {l.x, l.y, 10}))));
        }
        for (int e = 0; e < 6; ++e) {
            auto &lines = m.sketch.lines;
            const std::size_t i = pick(lines.size());
            const Sketch::Line here = lines[i], next = lines[(i + 1) % lines.size()], prev = lines[(i + lines.size() - 1) % lines.size()];
            switch (pick(5)) {
            case 0: m.sketch.split(here.id, 0.3 + 0.1 * static_cast<double>(pick(5))); break;
            case 1:
                m.sketch.cut_corner(here.id, here.x + 0.3 * (prev.x - here.x), here.y + 0.3 * (prev.y - here.y),
                                    here.x + 0.3 * (next.x - here.x), here.y + 0.3 * (next.y - here.y));
                break;
            case 2: if (lines.size() > 4) m.sketch.remove(here.id); break;
            case 3: m.sketch.rotate(static_cast<int>(i)); break;
            case 4: m.sketch.reverse(); break;
            }
        }
        const NamedShape after = build(m);
        const auto root = [](const std::string &id) { return id.substr(0, id.find('.')); };
        for (const auto &[key, ref] : refs) {
            const std::string a = key.substr(0, key.find('|')), b = key.substr(key.find('|') + 1);
            std::optional<gp_Pnt> truth; // where lines a and b (or their pieces) still meet, if they do
            for (std::size_t i = 0; i < m.sketch.lines.size(); ++i) {
                const auto &l = m.sketch.lines[i];
                const auto &p = m.sketch.lines[(i + m.sketch.lines.size() - 1) % m.sketch.lines.size()];
                if ((root(p.id) == a && root(l.id) == b) || (root(p.id) == b && root(l.id) == a)) truth = gp_Pnt(l.x, l.y, 10);
            }
            const naming::Resolution r = naming::resolve(ref, after);
            ++checks;
            if (r.status == Status::Found) {
                if (!truth) ++wrong;
                else wrong += !same_places(r.edges, {*truth});
            } else if (truth) ++not_found;
            else false_alarm += r.status != Status::Lost;
        }
    }
    std::printf("Random edits: %d references checked over %d models: %d wrong, %d missed, %d misreported.\n", checks, rounds,
                wrong, not_found, false_alarm);
    return wrong == 0 && not_found == 0 && false_alarm == 0;
}

} // namespace

int main() {
    try {
        const bool a = run_cases();
        const bool b = run_random(300);
        std::printf("\nS1 %s\n", a && b ? "PASSED" : "FAILED");
        return a && b ? 0 : 1;
    } catch (const Standard_Failure &e) {
        std::printf("OCCT error: %s\n", e.what());
    } catch (const std::exception &e) {
        std::printf("Error: %s\n", e.what());
    }
    return 2;
}
