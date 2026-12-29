// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Exact formulas for lines, circles and arcs. Nothing here is approximated by short lines.
#include "curves.hpp"

#include "expression.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cad::sketch {
namespace {

constexpr double kPi = std::numbers::pi;

double angle_at(const Edge &e, Point2 p) { return std::atan2(p.y - e.centre.y, p.x - e.centre.x); }
Point2 at_angle(const Edge &e, double a) { return {e.centre.x + e.radius * std::cos(a), e.centre.y + e.radius * std::sin(a)}; }

// How far an arc or circle has turned when it gets to a point, from 0 to 2 pi.
double turned(const Edge &e, Point2 p) {
    double a = angle_at(e, p) - (e.kind == Kind::Circle ? 0 : angle_at(e, e.from));
    if (!e.left_turn) a = -a;
    while (a < 0) a += 2 * kPi;
    while (a >= 2 * kPi) a -= 2 * kPi;
    return a;
}

} // namespace

std::string place(Point2 p) {
    const auto number = [](double v) {
        const double rounded = std::round(v * 1000) / 1000;
        return format(rounded == 0 ? 0 : rounded);
    };
    return "(" + number(p.x) + ", " + number(p.y) + ")";
}

double Edge::sweep() const {
    if (kind == Kind::Line) return 0;
    if (kind == Kind::Circle) return left_turn ? 2 * kPi : -2 * kPi;
    double a = std::atan2(to.y - centre.y, to.x - centre.x) - std::atan2(from.y - centre.y, from.x - centre.x);
    if (left_turn) return a > 0 ? a : a + 2 * kPi;
    return a < 0 ? a : a - 2 * kPi;
}

std::vector<Edge> edges_of(const std::vector<Shape> &shapes) {
    std::vector<Edge> edges;
    for (const Shape &s : shapes) {
        if (s.construction || s.kind == Kind::Point) continue;
        Edge e{s.name, s.kind, {}, {}, {}, 0, true};
        if (s.kind == Kind::Line) e.from = s.point(0), e.to = s.point(1);
        else e.centre = s.point(0), e.radius = s.at.back(), e.left_turn = !s.clockwise;
        if (s.kind == Kind::Arc) e.from = s.point(1), e.to = s.point(2);
        edges.push_back(e);
    }
    return edges;
}

bool on_arc(const Edge &e, Point2 p) {
    if (e.kind == Kind::Circle || distance(p, e.from) < kSame || distance(p, e.to) < kSame) return true;
    return turned(e, p) <= std::abs(e.sweep());
}

Point2 middle(const Edge &e) {
    if (e.kind == Kind::Line) return {(e.from.x + e.to.x) / 2, (e.from.y + e.to.y) / 2};
    if (e.kind == Kind::Circle) return at_angle(e, 1.0);
    return at_angle(e, angle_at(e, e.from) + e.sweep() / 2);
}

double length(const Edge &e) { return e.kind == Kind::Line ? distance(e.from, e.to) : std::abs(e.sweep()) * e.radius; }

double along(const Edge &e, Point2 p) {
    if (e.kind == Kind::Line) return dot(p - e.from, e.to - e.from) / distance(e.from, e.to);
    if (e.kind == Kind::Arc && distance(p, e.from) < kSame) return 0;
    if (e.kind == Kind::Arc && distance(p, e.to) < kSame) return length(e);
    return turned(e, p) * e.radius;
}

double distance(const Edge &e, Point2 p) {
    const double ends = std::min(distance(p, e.from), distance(p, e.to));
    if (e.kind == Kind::Line) {
        const double size = distance(e.from, e.to), t = along(e, p);
        return t > 0 && t < size ? std::abs(cross(e.to - e.from, p - e.from)) / size : ends;
    }
    const double round = std::abs(distance(p, e.centre) - e.radius);
    return e.kind == Kind::Circle || on_arc(e, p) ? round : ends;
}

void turn_around(Loop &loop) {
    std::reverse(loop.begin(), loop.end());
    for (Edge &e : loop) std::swap(e.from, e.to), e.left_turn = !e.left_turn;
}

Box box_of(const Edge &e) {
    if (e.kind != Kind::Line) return {e.centre.x - e.radius, e.centre.y - e.radius, e.centre.x + e.radius, e.centre.y + e.radius};
    return {std::min(e.from.x, e.to.x), std::min(e.from.y, e.to.y), std::max(e.from.x, e.to.x), std::max(e.from.y, e.to.y)};
}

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

// Counts how often a line from the point to the right crosses the loop. An arc is cut where it is highest and lowest, so that each piece
// goes only up or only down. Each piece owns its lower end and not its upper one, so a line through a corner counts it exactly once.
bool contains(const Loop &loop, Point2 p) {
    if (loop[0].kind == Kind::Circle) return distance(p, loop[0].centre) < loop[0].radius;
    bool inside = false;
    const auto between = [&](double y0, double y1) { return (y0 > p.y) != (y1 > p.y); };
    for (const Edge &e : loop) {
        if (e.kind == Kind::Line) {
            if (between(e.from.y, e.to.y) && p.x < e.from.x + (p.y - e.from.y) / (e.to.y - e.from.y) * (e.to.x - e.from.x)) inside = !inside;
            continue;
        }
        const double off = p.y - e.centre.y, half = std::sqrt(std::max(0.0, e.radius * e.radius - off * off));
        const Edge ahead = e.left_turn ? e : Edge{e.name, e.kind, e.to, e.from, e.centre, e.radius, true}; // always counter-clockwise
        const auto crosses = [&](double from, double to, bool right) {
            if (between(from, to) && p.x < e.centre.x + (right ? half : -half)) inside = !inside;
        };
        const double low = e.centre.y - e.radius, high = e.centre.y + e.radius;
        // Counter-clockwise, the right half goes up and the left half goes down.
        const bool starts_right = ahead.from.x > e.centre.x || (ahead.from.x == e.centre.x && ahead.from.y < e.centre.y);
        const bool ends_right = ahead.to.x > e.centre.x || (ahead.to.x == e.centre.x && ahead.to.y > e.centre.y);
        const bool same_half = starts_right == ends_right, direct = same_half && (starts_right ? ahead.to.y > ahead.from.y : ahead.to.y < ahead.from.y);
        if (direct) {
            crosses(ahead.from.y, ahead.to.y, starts_right);
            continue;
        }
        crosses(ahead.from.y, starts_right ? high : low, starts_right);
        if (same_half) crosses(low, high, !starts_right);
        crosses(ends_right ? low : high, ahead.to.y, ends_right);
    }
    return inside;
}

} // namespace cad::sketch
