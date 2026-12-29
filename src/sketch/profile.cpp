// SPDX-License-Identifier: LGPL-2.1-or-later
#include "profile.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace cad::sketch {
namespace {

constexpr double kSame = 1e-6;     // mm; ends closer than this are one point
constexpr double kNearEnd = 1e-3;  // mm; where two shapes are joined smoothly, rounding moves their crossing point this far
constexpr double kPi = std::numbers::pi;

double distance(Point2 a, Point2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
double cross(Point2 a, Point2 b) { return a.x * b.y - a.y * b.x; }
Point2 operator-(Point2 a, Point2 b) { return {a.x - b.x, a.y - b.y}; }

std::string place(Point2 p) {
    const auto number = [](double v) {
        const double rounded = std::round(v * 1000) / 1000;
        return format(rounded == 0 ? 0 : rounded);
    };
    return "(" + number(p.x) + ", " + number(p.y) + ")";
}

double angle_at(const Edge &e, Point2 p) { return std::atan2(p.y - e.centre.y, p.x - e.centre.x); }
Point2 at_angle(const Edge &e, double a) { return {e.centre.x + e.radius * std::cos(a), e.centre.y + e.radius * std::sin(a)}; }

// Is a point on the circle within the arc?
bool on_arc(const Edge &e, Point2 p) {
    if (e.kind == Kind::Circle || distance(p, e.from) < kSame || distance(p, e.to) < kSame) return true;
    double turned = angle_at(e, p) - angle_at(e, e.from);
    if (!e.left_turn) turned = -turned;
    while (turned < 0) turned += 2 * kPi;
    return turned <= std::abs(e.sweep());
}

Point2 middle(const Edge &e) {
    if (e.kind == Kind::Line) return {(e.from.x + e.to.x) / 2, (e.from.y + e.to.y) / 2};
    if (e.kind == Kind::Circle) return at_angle(e, 1.0);
    return at_angle(e, angle_at(e, e.from) + e.sweep() / 2);
}

struct Box {
    double x0, y0, x1, y1;
};
Box box_of(const Edge &e) {
    if (e.kind != Kind::Line) return {e.centre.x - e.radius, e.centre.y - e.radius, e.centre.x + e.radius, e.centre.y + e.radius};
    return {std::min(e.from.x, e.to.x), std::min(e.from.y, e.to.y), std::max(e.from.x, e.to.x), std::max(e.from.y, e.to.y)};
}
bool apart(const Box &a, const Box &b) { return a.x1 < b.x0 - kSame || b.x1 < a.x0 - kSame || a.y1 < b.y0 - kSame || b.y1 < a.y0 - kSame; }

// Points where two edges cross or touch. If they run along each other, the middle of that stretch, and "overlap" is set.
std::vector<Point2> meet(const Edge &a, const Edge &b, bool &overlap) {
    std::vector<Point2> out;
    if (a.kind == Kind::Line && b.kind == Kind::Line) {
        const Point2 u = a.to - a.from, v = b.to - b.from, w = b.from - a.from;
        const double lu = std::hypot(u.x, u.y), lv = std::hypot(v.x, v.y), turn = cross(u, v) / (lu * lv);
        const auto along = [&](Point2 p) { return ((p.x - a.from.x) * u.x + (p.y - a.from.y) * u.y) / lu; };
        if (std::abs(turn) * std::min(lu, lv) < kSame) { // parallel
            if (std::abs(cross(u, w)) / lu > kSame) return out;
            const double from = std::max(0.0, std::min(along(b.from), along(b.to))), to = std::min(lu, std::max(along(b.from), along(b.to)));
            if (to - from > kNearEnd) overlap = true, out.push_back({a.from.x + u.x / lu * (from + to) / 2, a.from.y + u.y / lu * (from + to) / 2});
            else if (to - from > -kSame) out.push_back({a.from.x + u.x / lu * from, a.from.y + u.y / lu * from});
            return out;
        }
        const double t = cross(w, v) / cross(u, v), s = cross(w, u) / cross(u, v);
        if (t * lu > -kSame && (t - 1) * lu < kSame && s * lv > -kSame && (s - 1) * lv < kSame) out.push_back({a.from.x + t * u.x, a.from.y + t * u.y});
        return out;
    }
    if (a.kind == Kind::Line || b.kind == Kind::Line) {
        const Edge &l = a.kind == Kind::Line ? a : b, &c = a.kind == Kind::Line ? b : a;
        const Point2 u = l.to - l.from;
        const double length = std::hypot(u.x, u.y), off = cross(u, c.centre - l.from) / length;
        if (std::abs(off) > c.radius + kSame) return out;
        const double foot = ((c.centre.x - l.from.x) * u.x + (c.centre.y - l.from.y) * u.y) / length, half = std::sqrt(std::max(0.0, c.radius * c.radius - off * off));
        for (const double t : {foot - half, foot + half}) {
            const Point2 p{l.from.x + u.x / length * t, l.from.y + u.y / length * t};
            if (t > -kSame && t < length + kSame && on_arc(c, p)) out.push_back(p);
        }
        return out;
    }
    const double d = distance(a.centre, b.centre);
    if (d < kSame && std::abs(a.radius - b.radius) < kSame) { // the same circle
        for (const Edge *e : {&a, &b}) {
            const Edge &other = e == &a ? b : a;
            for (const Point2 p : {middle(*e), e->from, e->to}) {
                if (e->kind == Kind::Circle ? false : !on_arc(other, p)) continue;
                const bool inside = other.kind == Kind::Circle || (distance(p, other.from) > kNearEnd && distance(p, other.to) > kNearEnd);
                if (inside) overlap = true, out.push_back(p);
                if (inside) return out;
            }
        }
        return out;
    }
    if (d > a.radius + b.radius + kSame || d < std::abs(a.radius - b.radius) - kSame) return out;
    const double x = (d * d + a.radius * a.radius - b.radius * b.radius) / (2 * d), h = std::sqrt(std::max(0.0, a.radius * a.radius - x * x));
    const Point2 u{(b.centre.x - a.centre.x) / d, (b.centre.y - a.centre.y) / d};
    for (const double s : {-h, h}) {
        const Point2 p{a.centre.x + u.x * x - u.y * s, a.centre.y + u.y * x + u.x * s};
        if (on_arc(a, p) && on_arc(b, p)) out.push_back(p);
    }
    return out;
}

void turn_around(Loop &loop) {
    std::reverse(loop.begin(), loop.end());
    for (Edge &e : loop) std::swap(e.from, e.to), e.left_turn = !e.left_turn;
}

// Inside the polygon through the corners, corrected by the pieces between each arc and its chord.
bool contains(const Loop &loop, Point2 p) {
    if (loop[0].kind == Kind::Circle) return distance(p, loop[0].centre) < loop[0].radius;
    bool inside = false;
    for (const Edge &e : loop) {
        if ((e.from.y > p.y) != (e.to.y > p.y) && p.x < e.from.x + (p.y - e.from.y) / (e.to.y - e.from.y) * (e.to.x - e.from.x)) inside = !inside;
        if (e.kind != Kind::Arc || distance(p, e.centre) >= e.radius) continue;
        const Point2 chord = e.to - e.from;
        const double here = cross(chord, p - e.from), arc = cross(chord, middle(e) - e.from);
        if ((here > 0) == (arc > 0) && here != 0) inside = !inside;
    }
    return inside;
}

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

double Edge::sweep() const {
    if (kind == Kind::Line) return 0;
    if (kind == Kind::Circle) return left_turn ? 2 * kPi : -2 * kPi;
    double a = std::atan2(to.y - centre.y, to.x - centre.x) - std::atan2(from.y - centre.y, from.x - centre.x);
    if (left_turn) return a > 0 ? a : a + 2 * kPi;
    return a < 0 ? a : a - 2 * kPi;
}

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
        const double a = r * r / 2 * (t - std::sin(t)), out_from_centre = 2.0 / 3 * std::pow(r * std::sin(t / 2), 3), direction = angle_at(e, e.from) + t / 2;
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

Profile find_profile(const std::vector<Shape> &shapes) {
    std::vector<Edge> edges;
    for (const Shape &s : shapes) {
        if (s.construction || s.kind == Kind::Point) continue;
        Edge e{s.name, s.kind, {}, {}, {}, 0, true};
        if (s.kind == Kind::Line) e.from = s.point(0), e.to = s.point(1);
        else e.centre = s.point(0), e.radius = s.at.back(), e.left_turn = !s.clockwise;
        if (s.kind == Kind::Arc) e.from = s.point(1), e.to = s.point(2);
        edges.push_back(e);
    }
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
