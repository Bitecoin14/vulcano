// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Can a sketch be dragged with the mouse without making the window wait (step 0 of M3.1, question 2)? One step has to fit into one
// picture, 16.7 ms, also for sketches that can't be solved in groups, and also while the pointer is where the point can't go. That is the
// usual case: a point with one freedom is almost never exactly under the pointer.
#include "perf.hpp"
#include "sketch.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numbers>

using namespace cad::sketch;

namespace {

constexpr double pi = std::numbers::pi, limit_ms = 1000.0 / 60;

struct Builder {
    Drawing d;
    void line(const std::string &n, Point2 a, Point2 b) { d.shapes.push_back({n, Kind::Line, {a.x, a.y, b.x, b.y}}); }
    void circle(const std::string &n, Point2 c, double r) { d.shapes.push_back({n, Kind::Circle, {c.x, c.y, r}}); }
    void rule(Rule r, std::vector<std::string> of, double value = 0) { d.constraints.push_back({"c" + std::to_string(d.constraints.size()), r, std::move(of), value}); }
};
std::string n(const char *text, int i) { return text + std::to_string(i); }
double distance(Point2 a, Point2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct Case {
    Drawing drawing;
    std::string point;
    double size = 0;                           // of the circle in which the pointer moves
    std::function<Point2(Point2)> best = {};   // where the point should be, if there is a formula
};

// Steps up and steps down, all level or upright, every third with a length. An everyday outline.
Case outline(int constraints) {
    Builder b;
    const int half = std::max(2, constraints / 5);
    std::vector<Point2> p{{0, 0}};
    for (int i = 0; i < half; ++i) p.push_back({p.back().x + 10, p.back().y}), p.push_back({p.back().x, p.back().y + (i % 2 ? -6.0 : 9.0)});
    p.push_back({p.back().x, -20}), p.push_back({0, -20});
    const int count = static_cast<int>(p.size());
    for (int i = 0; i < count; ++i) {
        b.line(n("l", i), p[i], p[(i + 1) % count]);
        b.rule(std::abs(p[i].y - p[(i + 1) % count].y) < 1e-9 ? Rule::Horizontal : Rule::Vertical, {n("l", i)});
        if (i % 3 == 0 && i + 2 < count) b.rule(Rule::Distance, {n("l", i)}, distance(p[i], p[(i + 1) % count]));
    }
    for (int i = 0; i < count; ++i) b.rule(Rule::Coincident, {n("l", i) + ".end", n("l", (i + 1) % count) + ".start"});
    return {b.d, n("l", count / 2) + ".end", 15};
}

// Lines and arcs that go over into each other smoothly, with equal radii. Everything depends on everything.
Case rounded(int constraints) {
    Builder b;
    const int count = std::max(3, constraints / 7);
    const double r = 8, ring = 25.0 * count / pi;
    for (int i = 0; i < count; ++i) { // a regular shape with round corners
        const double a = 2 * pi * i / count, next = 2 * pi * (i + 1) / count, half = pi / count;
        const Point2 out{std::cos(a + half), std::sin(a + half)}, c{ring * std::cos(a), ring * std::sin(a)}, d{ring * std::cos(next), ring * std::sin(next)};
        const Point2 from{c.x + r * out.x, c.y + r * out.y}, to{d.x + r * out.x, d.y + r * out.y};
        const Point2 far{d.x + r * std::cos(next + half), d.y + r * std::sin(next + half)};
        b.line(n("l", i), from, to);
        b.d.shapes.push_back({n("a", i), Kind::Arc, {d.x, d.y, to.x, to.y, far.x, far.y, r}});
        if (i) b.rule(Rule::Equal, {n("a", i), "a0"});
        b.rule(Rule::Coincident, {n("l", i) + ".end", n("a", i) + ".start"});
        b.rule(Rule::Coincident, {n("a", i) + ".end", n("l", (i + 1) % count) + ".start"});
        b.rule(Rule::Tangent, {n("l", i), n("a", i)});
        b.rule(Rule::Tangent, {n("a", i), n("l", (i + 1) % count)});
        if (i % 3 == 0) b.rule(Rule::Distance, {n("l", i)}, distance(from, to));
    }
    b.rule(Rule::Radius, {"a0"}, r);
    return {b.d, n("a", count / 2) + ".centre", 12};
}

// A strip of triangles whose sides are all as long as the first one, held at one corner. It can only turn, so the far corner stays on a
// circle, and the right answer is known: the point of the circle in the direction of the pointer.
Case strip(int constraints) {
    Builder b;
    const int count = std::max(3, constraints / 4);
    const auto p = [](int i) { return Point2{i * 5.0, i % 2 ? 5 * std::sqrt(3.0) : 0.0}; };
    b.line("s0", p(0), p(1)), b.rule(Rule::Coincident, {"s0.start", "origin"}), b.rule(Rule::Distance, {"s0"}, 10);
    int k = 1;
    for (int i = 2; i <= count; ++i) {
        b.line(n("s", k), p(i - 2), p(i)), b.line(n("s", k + 1), p(i - 1), p(i));
        b.rule(Rule::Equal, {n("s", k), "s0"}), b.rule(Rule::Equal, {n("s", k + 1), "s0"});
        b.rule(Rule::Coincident, {n("s", k + 1) + ".end", n("s", k) + ".end"});
        b.rule(Rule::Coincident, {n("s", k + 1) + ".start", i == 2 ? "s0.end" : n("s", k - 2) + ".end"});
        if (i > 2) b.rule(Rule::Coincident, {n("s", k) + ".start", i == 3 ? "s0.end" : n("s", k - 4) + ".end"});
        else b.rule(Rule::Coincident, {n("s", k) + ".start", "origin"});
        k += 2;
    }
    const double far = std::hypot(p(count).x, p(count).y);
    return {b.d, n("s", k - 1) + ".end", far / 3, [far](Point2 t) {
                const double l = std::hypot(t.x, t.y);
                return Point2{t.x / l * far, t.y / l * far};
            }};
}

// The left half mirrors the right half.
Case mirrored(int constraints) {
    Builder b;
    const int count = std::max(2, constraints / 5);
    for (int i = 0; i < count; ++i) {
        const Point2 p{10.0 + 5 * std::sin(i * 1.3), 8.0 * i}, q{10.0 + 5 * std::sin((i + 1) * 1.3), 8.0 * (i + 1)};
        b.line(n("r", i), p, q), b.line(n("l", i), {-p.x, p.y}, {-q.x, q.y});
        b.rule(Rule::Symmetric, {n("r", i) + ".end", n("l", i) + ".end", "y_axis"});
        if (i == 0) b.rule(Rule::Symmetric, {"r0.start", "l0.start", "y_axis"});
        else b.rule(Rule::Coincident, {n("r", i - 1) + ".end", n("r", i) + ".start"}), b.rule(Rule::Coincident, {n("l", i - 1) + ".end", n("l", i) + ".start"});
        b.rule(Rule::Distance, {n("r", i)}, distance(p, q));
    }
    return {b.d, n("r", count / 2) + ".end", 12};
}

// A closed chain of bars with fixed lengths, held at one corner.
Case chain(int constraints) {
    Builder b;
    const int count = std::max(4, constraints / 2);
    const double r = 5 / std::sin(pi / count);
    const auto p = [&](int i) { return Point2{r * std::cos(2 * pi * i / count) - r, r * std::sin(2 * pi * i / count)}; };
    for (int i = 0; i < count; ++i) b.line(n("l", i), p(i), p(i + 1)), b.rule(Rule::Distance, {n("l", i)}, 10);
    for (int i = 0; i < count; ++i) b.rule(Rule::Coincident, {n("l", i) + ".end", n("l", (i + 1) % count) + ".start"});
    b.rule(Rule::Coincident, {"l0.start", "origin"});
    return {b.d, n("l", count / 2) + ".end", r / 2};
}

double at(std::vector<double> v, double share) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(share * static_cast<double>(v.size())))];
}

} // namespace

int main() {
    struct Kind_ {
        const char *name;
        Case (*make)(int);
    };
    const Kind_ kinds[] = {{"outline", outline}, {"rounded", rounded}, {"strip", strip}, {"mirrored", mirrored}, {"chain", chain}};
    bool good = true;
    std::printf("One step in ms: middle, slowest 5%%, slowest. The pointer moves in a circle, 120 steps.\n%-10s %11s %24s %12s %14s\n", "Sketch", "constraints", "step", "release", "off the best");
    for (const Kind_ &kind : kinds)
        for (const int size : {25, 50, 100, 200}) {
            const Case c = kind.make(size);
            const Solution start = solve(c.drawing);
            Drag drag(c.drawing, start.memory, c.point);
            if (!drag.can_move()) {
                std::printf("%-10s the point can't move\n", kind.name), good = false;
                continue;
            }
            const Point2 home = drag.point();
            std::vector<double> ms;
            double off = 0;
            for (int i = 1; i <= 120; ++i) {
                const double a = 2 * pi * i / 60;
                const Point2 target{home.x + c.size * std::sin(a), home.y + c.size * (1 - std::cos(a))};
                const auto from = cad::perf::now_ns();
                drag.to(target);
                ms.push_back(static_cast<double>(cad::perf::now_ns() - from) / 1e6);
                if (c.best) off = std::max(off, distance(drag.point(), c.best(target)));
            }
            const auto from = cad::perf::now_ns();
            const Solution end = drag.finish();
            const double release = static_cast<double>(cad::perf::now_ns() - from) / 1e6;
            // The next solve checks every constraint with its own formulas, and must not move anything.
            const Solution again = solve(c.drawing, end.memory);
            bool same = again.freedom == start.freedom;
            for (std::size_t i = 0; i < end.shapes.size(); ++i) same &= end.shapes[i].at == again.shapes[i].at;
            const bool fast = at(ms, 0.95) < limit_ms || c.drawing.constraints.size() > 120; // the limit in the plan is for 100 constraints
            std::printf("%-10s %11zu %8.2f %7.2f %7.2f %9.1f %14s%s%s\n", kind.name, c.drawing.constraints.size(), at(ms, 0.5), at(ms, 0.95), at(ms, 1), release,
                        c.best ? (std::to_string(off) + " mm").c_str() : "", same ? "" : "  MOVED AFTERWARDS", fast ? "" : "  TOO SLOW");
            good &= same && fast && off < 0.01;
        }
    std::printf("\nDragging %s\n", good ? "PASSED" : "FAILED");
    return good ? 0 : 1;
}
