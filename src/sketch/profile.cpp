// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Joins shapes at their ends to loops, and checks that no two shapes cross. Then it sorts the loops: one inside another is a hole,
// and one inside a hole is an outline again. Areas come from exact formulas for lines and arcs.
#include "profile.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace cad::sketch {
namespace {

void check_crossings(const std::vector<Loop> &loops) {
    std::vector<const Edge *> edges;
    for (const Loop &loop : loops)
        for (const Edge &e : loop) edges.push_back(&e);
    std::vector<Box> boxes;
    for (const Edge *e : edges) boxes.push_back(box_of(*e));
    std::vector<std::size_t> order(edges.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return boxes[a].x0 < boxes[b].x0; });
    for (std::size_t i = 0; i < order.size(); ++i)
        for (std::size_t k = i + 1; k < order.size() && boxes[order[k]].x0 <= boxes[order[i]].x1 + kSame; ++k) {
            if (apart(boxes[order[i]], boxes[order[k]])) continue;
            const Edge &a = *edges[std::min(order[i], order[k])], &b = *edges[std::max(order[i], order[k])];
            bool overlap = false;
            for (const Point2 p : meet(a, b, overlap)) {
                if (overlap) throw Error(a.name + " and " + b.name + " lie on top of each other near " + place(p) + ". Delete one of them.");
                bool joint = false; // the place where the two are joined
                if (a.kind != Kind::Circle && b.kind != Kind::Circle)
                    for (const Point2 q : {a.from, a.to})
                        for (const Point2 r : {b.from, b.to}) joint |= distance(q, r) < kSame && distance(p, q) < kNearEnd;
                if (!joint) throw Error("The outline crosses or touches itself at " + place(p) + ", where " + a.name + " and " + b.name + " meet. Move or shorten one of them, or make it a construction line.");
            }
        }
}

} // namespace

Area measure(const Loop &loop) {
    Area out;
    for (const Edge &e : loop) {
        const double t = e.sweep(), r = e.radius;
        if (e.kind == Kind::Circle) {
            const double a = r * r * t / 2;
            out.area += a, out.moment_x += a * e.centre.x, out.moment_y += a * e.centre.y;
            continue;
        }
        const double c = cross(e.from, e.to);
        out.area += c / 2, out.moment_x += c * (e.from.x + e.to.x) / 6, out.moment_y += c * (e.from.y + e.to.y) / 6;
        if (e.kind != Kind::Arc) continue;
        // The piece between the chord and the arc.
        const double a = r * r / 2 * (t - std::sin(t)), out_from_centre = 2.0 / 3 * std::pow(r * std::sin(t / 2), 3), direction = std::atan2(e.from.y - e.centre.y, e.from.x - e.centre.x) + t / 2;
        out.area += a, out.moment_x += a * e.centre.x + out_from_centre * std::cos(direction), out.moment_y += a * e.centre.y + out_from_centre * std::sin(direction);
    }
    return out;
}

Area measure(const Profile &profile) {
    Area out;
    const auto add = [&](const Loop &loop) {
        const Area a = measure(loop);
        out.area += a.area, out.moment_x += a.moment_x, out.moment_y += a.moment_y;
    };
    for (const Region &r : profile.regions) {
        add(r.outer);
        for (const Loop &hole : r.holes) add(hole); // they run the other way round, so their area is negative
    }
    return out;
}

std::pair<double, double> reach(const Profile &profile, Point2 point, Point2 direction) {
    double low = 1e300, high = -1e300;
    const double length = std::hypot(direction.x, direction.y);
    const auto off = [&](Point2 p) { return cross(direction, p - point) / length; };
    const auto note = [&](Point2 p) { low = std::min(low, off(p)), high = std::max(high, off(p)); };
    for (const Region &r : profile.regions)
        for (const Edge &e : r.outer) {
            if (e.kind != Kind::Circle) note(e.from), note(e.to);
            if (e.kind == Kind::Line) continue;
            for (const double s : {-1.0, 1.0}) { // the points of the circle that are farthest from the line
                const Point2 p{e.centre.x - s * direction.y / length * e.radius, e.centre.y + s * direction.x / length * e.radius};
                if (on_arc(e, p)) note(p);
            }
        }
    return {low, high};
}

// Four steps: number the places where ends meet, refuse branches and open ends, follow each outline around, and find out which one
// lies in which.
Profile find_profile(const std::vector<Shape> &shapes) {
    const std::vector<Edge> edges = edges_of(shapes);
    if (edges.empty()) throw Error("The sketch has no outline yet. Points and construction shapes don't count.");

    // Number the places where ends meet.
    struct End {
        std::size_t edge;
        bool at_end;
        Point2 p;
    };
    std::vector<End> ends;
    for (std::size_t i = 0; i < edges.size(); ++i)
        if (edges[i].kind != Kind::Circle) ends.push_back({i, false, edges[i].from}), ends.push_back({i, true, edges[i].to});
    std::vector<std::size_t> order(ends.size()), spot(ends.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = spot[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return ends[a].p.x < ends[b].p.x; });
    const auto root = [&](std::size_t i) {
        while (spot[i] != i) i = spot[i];
        return i;
    };
    for (std::size_t i = 0; i < order.size(); ++i)
        for (std::size_t k = i + 1; k < order.size() && ends[order[k]].p.x - ends[order[i]].p.x < kSame; ++k)
            if (distance(ends[order[i]].p, ends[order[k]].p) < kSame) {
                const std::size_t a = root(order[i]), b = root(order[k]);
                spot[std::max(a, b)] = std::min(a, b);
            }
    std::map<std::size_t, std::vector<std::size_t>> at_spot;
    for (std::size_t i = 0; i < ends.size(); ++i) at_spot[root(i)].push_back(i);
    const auto name = [&](std::size_t end) { return edges[ends[end].edge].name + (ends[end].at_end ? ".end" : ".start"); };
    std::vector<std::size_t> open;
    for (const auto &[where, list] : at_spot) {
        if (list.size() == 1) open.push_back(list[0]);
        if (list.size() < 3) continue;
        std::vector<std::string> names;
        for (const std::size_t i : list) names.push_back(edges[ends[i].edge].name);
        throw Error("The outline branches at " + place(ends[where].p) + ", where " + listed(names) + " meet. Only two can. Make the others construction lines, or delete them.");
    }
    if (!open.empty()) {
        std::size_t nearest = open.size() > 1 ? open[1] : open[0];
        for (const std::size_t i : open)
            if (i != open[0] && distance(ends[i].p, ends[open[0]].p) < distance(ends[nearest].p, ends[open[0]].p)) nearest = i;
        std::string text = "The outline is open at " + name(open[0]) + " " + place(ends[open[0]].p) + ".";
        if (nearest != open[0]) text += " The nearest other open end is " + name(nearest) + " " + place(ends[nearest].p) + ", " + format(std::round(distance(ends[nearest].p, ends[open[0]].p) * 1e6) / 1e6) + " mm away. Join them with a coincident constraint, or close the gap with a line.";
        throw Error(text);
    }

    // Follow each outline around.
    std::vector<Loop> loops;
    std::vector<char> used(edges.size(), 0);
    for (std::size_t start = 0; start < edges.size(); ++start) {
        if (used[start]) continue;
        used[start] = 1;
        Loop loop{edges[start]};
        if (edges[start].kind != Kind::Circle) {
            std::size_t end = 0; // the end at which we leave the current edge
            while (ends[end].edge != start || !ends[end].at_end) ++end;
            for (;;) {
                const auto &pair = at_spot.at(root(end));
                const std::size_t next = pair[0] == end ? pair[1] : pair[0], edge = ends[next].edge;
                if (used[edge]) break;
                used[edge] = 1;
                Edge e = edges[edge];
                if (ends[next].at_end) std::swap(e.from, e.to), e.left_turn = !e.left_turn;
                loop.push_back(e);
                end = next % 2 ? next - 1 : next + 1; // the ends of an edge are neighbours in the list
            }
        }
        loops.push_back(std::move(loop));
    }
    check_crossings(loops);
    for (Loop &loop : loops)
        if (measure(loop).area < 0) turn_around(loop);

    // A loop inside an odd number of others is a hole. It belongs to the smallest one around it.
    Profile out;
    std::vector<std::vector<std::size_t>> around(loops.size());
    for (std::size_t i = 0; i < loops.size(); ++i)
        for (std::size_t k = 0; k < loops.size(); ++k)
            if (i != k && contains(loops[k], middle(loops[i][0]))) around[i].push_back(k);
    std::map<std::size_t, std::size_t> region_of;
    for (std::size_t i = 0; i < loops.size(); ++i)
        if (around[i].size() % 2 == 0) region_of[i] = out.regions.size(), out.regions.push_back({loops[i], {}});
    for (std::size_t i = 0; i < loops.size(); ++i) {
        if (around[i].size() % 2 == 0) continue;
        for (const std::size_t k : around[i])
            if (around[k].size() + 1 == around[i].size()) {
                turn_around(loops[i]);
                out.regions[region_of.at(k)].holes.push_back(loops[i]);
                break;
            }
    }
    return out;
}

} // namespace cad::sketch
