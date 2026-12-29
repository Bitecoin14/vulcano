// SPDX-License-Identifier: LGPL-2.1-or-later
// S5: does FreeCAD's sketch solver work outside FreeCAD?
// Part 1 compares small sketches with answers worked out by hand. Part 2 measures sketches with 100 or more constraints
// against the 16.7 ms that one frame lasts at 60 frames per second.
#include <GCS.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kFrameMs = 1000.0 / 60.0;
constexpr double kTolerance = 1e-7; // mm

int failures = 0;

void check(bool ok, const std::string &what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

struct Sketch {
    GCS::System system;
    // The solver keeps pointers to the values and sorts them by address. In one block that never moves, the order is always
    // the same, and so is the result.
    std::vector<double> values = [] {
        std::vector<double> v;
        v.reserve(1 << 14);
        return v;
    }();
    GCS::VEC_pD unknowns;
    int tag = 0;

    double *fixed(double v) {
        if (values.size() == values.capacity()) std::abort();
        return &values.emplace_back(v);
    }
    double *unknown(double v) {
        unknowns.push_back(fixed(v));
        return unknowns.back();
    }
    GCS::Point point(double x, double y) {
        double *px = unknown(x);
        return {px, unknown(y)};
    }
    GCS::Point fixed_point(double x, double y) {
        double *px = fixed(x);
        return {px, fixed(y)};
    }
    static GCS::Line line(const GCS::Point &a, const GCS::Point &b) {
        GCS::Line l;
        l.p1 = a;
        l.p2 = b;
        return l;
    }
    GCS::Circle circle(double x, double y, double r) {
        GCS::Circle c;
        c.center = point(x, y);
        c.rad = unknown(r);
        return c;
    }
    GCS::Arc arc(double x, double y, double r, double from, double to) {
        GCS::Arc a;
        a.center = point(x, y);
        a.rad = unknown(r);
        a.startAngle = unknown(from);
        a.endAngle = unknown(to);
        a.start = point(x + r * std::cos(from), y + r * std::sin(from));
        a.end = point(x + r * std::cos(to), y + r * std::sin(to));
        system.addConstraintArcRules(a, 0);
        return a;
    }
    int next() { return ++tag; }

    bool solve() {
        system.declareUnknowns(unknowns);
        system.initSolution();
        const auto status = system.solve();
        if (status != GCS::SolveStatus::Success) return false;
        system.applySolution();
        return true;
    }
    int freedom() {
        system.declareUnknowns(unknowns);
        system.initSolution();
        return system.dofsNumber();
    }
};

bool near(const GCS::Point &p, double x, double y, double tolerance = kTolerance) {
    return std::hypot(*p.x - x, *p.y - y) < tolerance;
}

void known_answers() {
    std::puts("Known answers");
    { // Rectangle 40 x 25 from a badly drawn start.
        Sketch s;
        GCS::Point a = s.point(1, -2), b = s.point(37, 3), c = s.point(44, 22), d = s.point(-3, 28);
        GCS::Point origin = s.fixed_point(0, 0);
        s.system.addConstraintP2PCoincident(a, origin, s.next());
        s.system.addConstraintHorizontal(a, b, s.next());
        s.system.addConstraintVertical(b, c, s.next());
        s.system.addConstraintHorizontal(c, d, s.next());
        s.system.addConstraintVertical(d, a, s.next());
        check(s.freedom() == 2, "rectangle without dimensions has 2 degrees of freedom left");
        s.system.addConstraintP2PDistance(a, b, s.fixed(40), s.next());
        s.system.addConstraintP2PDistance(b, c, s.fixed(25), s.next());
        const bool solved = s.solve();
        check(solved && s.freedom() == 0 && near(b, 40, 0) && near(c, 40, 25) && near(d, 0, 25), "rectangle 40 x 25");
    }
    { // Triangle with sides 30, 40 and 50 has a right angle.
        Sketch s;
        GCS::Point a = s.fixed_point(0, 0), b = s.point(27, 1), c = s.point(3, 35);
        s.system.addConstraintHorizontal(a, b, s.next());
        s.system.addConstraintP2PDistance(a, b, s.fixed(30), s.next());
        s.system.addConstraintP2PDistance(a, c, s.fixed(40), s.next());
        s.system.addConstraintP2PDistance(b, c, s.fixed(50), s.next());
        check(s.solve() && near(b, 30, 0) && near(c, 0, 40), "triangle 30, 40, 50");
    }
    { // Circle touching two edges and one other circle: centre at (7,7); the other circle, radius 5, on the x axis' upper side.
        Sketch s;
        GCS::Point o = s.fixed_point(0, 0), x = s.fixed_point(100, 0), y = s.fixed_point(0, 100);
        GCS::Line lx = Sketch::line(o, x), ly = Sketch::line(o, y);
        GCS::Circle big = s.circle(9, 6, 5), small = s.circle(22, 4, 4);
        s.system.addConstraintCircleRadius(big, s.fixed(7), s.next());
        s.system.addConstraintCircleRadius(small, s.fixed(5), s.next());
        s.system.addConstraintTangent(lx, big, true, s.next());
        s.system.addConstraintTangent(ly, big, false, s.next());
        s.system.addConstraintTangent(lx, small, true, s.next());
        s.system.addConstraintTangent(big, small, s.next());
        // Centres are 12 apart and differ by 2 in height.
        check(s.solve() && near(big.center, 7, 7) && near(small.center, 7 + std::sqrt(140.0), 5), "tangent circles in a corner");
    }
    { // Slot: two half circles of radius 6 joined by two lines, centres 30 apart.
        Sketch s;
        GCS::Arc left = s.arc(1, 1, 5, 1.4, 4.9), right = s.arc(28, -1, 7, -1.7, 1.7);
        GCS::Point origin = s.fixed_point(0, 0);
        GCS::Line top = Sketch::line(right.end, left.start), bottom = Sketch::line(left.end, right.start);
        s.system.addConstraintP2PCoincident(left.center, origin, s.next());
        s.system.addConstraintHorizontal(left.center, right.center, s.next());
        s.system.addConstraintP2PDistance(left.center, right.center, s.fixed(30), s.next());
        s.system.addConstraintArcRadius(left, s.fixed(6), s.next());
        for (GCS::Arc *arc : {&left, &right})
            for (GCS::Line *line : {&top, &bottom}) {
                GCS::Point &joint = arc == &left ? (line == &top ? arc->start : arc->end) : (line == &top ? arc->end : arc->start);
                s.system.addConstraintPerpendicular(line->p1, line->p2, arc->center, joint, s.next());
            }
        check(s.freedom() == 1, "slot without equal radii has 1 degree of freedom left");
        s.system.addConstraintEqualRadius(left, right, s.next());
        check(s.solve() && s.freedom() == 0 && near(left.start, 0, 6) && near(left.end, 0, -6) && near(right.end, 30, 6) &&
                  near(right.start, 30, -6) && std::abs(*right.rad - 6) < kTolerance,
              "slot 30 x 12 with tangent ends");
    }
    { // Angle, midpoint and symmetry.
        Sketch s;
        GCS::Point o = s.fixed_point(0, 0), x = s.fixed_point(10, 0);
        GCS::Point a = s.point(15, 14), m = s.point(8, 3), mirror = s.point(16, -9);
        GCS::Line axis = Sketch::line(o, x), ray = Sketch::line(o, a);
        s.system.addConstraintP2PDistance(o, a, s.fixed(20), s.next());
        s.system.addConstraintL2LAngle(axis, ray, s.fixed(kPi / 6), s.next());
        s.system.addConstraintP2PSymmetric(o, a, m, s.next());
        s.system.addConstraintP2PSymmetric(a, mirror, axis, s.next());
        const double h = 10 * std::sqrt(3.0);
        check(s.solve() && near(a, h, 10) && near(m, h / 2, 5) && near(mirror, h, -10), "30 degree angle, midpoint and symmetry");
    }
}

void bad_constraints() {
    std::puts("Constraints that repeat or contradict each other");
    for (const double top : {40.0, 50.0}) {
        Sketch s;
        GCS::Point a = s.fixed_point(0, 0), b = s.point(41, 1), c = s.point(39, 24), d = s.point(1, 26);
        s.system.addConstraintHorizontal(a, b, s.next());
        s.system.addConstraintVertical(b, c, s.next());
        s.system.addConstraintHorizontal(c, d, s.next());
        s.system.addConstraintVertical(d, a, s.next());
        s.system.addConstraintP2PDistance(b, c, s.fixed(25), s.next());
        const int first = s.next(), second = s.next();
        s.system.addConstraintP2PDistance(a, b, s.fixed(40), first);
        s.system.addConstraintP2PDistance(c, d, s.fixed(top), second);
        s.freedom();
        GCS::VEC_I conflicting, redundant;
        s.system.getConflicting(conflicting);
        s.system.getRedundant(redundant);
        const auto has = [](const GCS::VEC_I &v, int t) { return std::find(v.begin(), v.end(), t) != v.end(); };
        if (top == 40.0)
            check(conflicting.empty() && redundant.size() == 1, "repeated width is reported as redundant, not as a conflict");
        else
            check(has(conflicting, first) && has(conflicting, second), "widths of 40 and 50 are both named as conflicting");
    }
}

// An open chain of lines, each with a length and an angle to the one before it. The answer follows from trigonometry.
struct Chain {
    Sketch s;
    std::vector<GCS::Line> lines;
    std::vector<double *> lengths, angles;
    int constraints = 0;
    static constexpr double kArm[3] = {1.0, -1.4, 1.2}; // keeps the freely moving end bent

    Chain(int n, unsigned seed, int free_joints) {
        std::mt19937 random(seed);
        const auto between = [&](double lo, double hi) { return lo + (hi - lo) * (random() / 4294967295.0); };
        for (int i = 0; i < n; ++i) {
            lengths.push_back(s.fixed(std::round(between(10, 30))));
            angles.push_back(s.fixed(i >= n - 3 ? kArm[i - (n - 3)] : between(-0.9, 0.9)));
        }
        const auto exact = expected();
        const auto drawn = [&](int i) { return s.point(exact[i].first + between(-1, 1), exact[i].second + between(-1, 1)); };
        for (int i = 0; i < n; ++i) {
            const GCS::Point from = drawn(i);
            lines.push_back(Sketch::line(from, drawn(i + 1)));
        }
        GCS::Point o = s.fixed_point(0, 0), x = s.fixed_point(1, 0);
        GCS::Line axis = Sketch::line(o, x);
        s.system.addConstraintP2PCoincident(lines[0].p1, o, s.next());
        for (int i = 0; i < n; ++i) {
            if (i > 0) s.system.addConstraintP2PCoincident(lines[i - 1].p2, lines[i].p1, s.next());
            s.system.addConstraintP2PDistance(lines[i].p1, lines[i].p2, lengths[i], s.next());
            if (i < n - free_joints) s.system.addConstraintL2LAngle(i ? lines[i - 1] : axis, lines[i], angles[i], s.next());
        }
        constraints = s.tag;
    }
    std::vector<std::pair<double, double>> expected() const {
        std::vector<std::pair<double, double>> points{{0, 0}};
        double heading = 0;
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            heading += *angles[i];
            points.emplace_back(points.back().first + *lengths[i] * std::cos(heading),
                                points.back().second + *lengths[i] * std::sin(heading));
        }
        return points;
    }
    double error() const {
        const auto e = expected();
        double worst = 0;
        for (std::size_t i = 0; i < lines.size(); ++i)
            worst = std::max(worst, std::hypot(*lines[i].p2.x - e[i + 1].first, *lines[i].p2.y - e[i + 1].second));
        return worst;
    }
};

struct Times {
    std::vector<double> ms;
    double at(double share) {
        std::sort(ms.begin(), ms.end());
        return ms[std::min(ms.size() - 1, static_cast<std::size_t>(share * ms.size()))];
    }
};

void speed() {
    std::puts("Speed (median / slowest 5%; one frame is 16.7 ms)");
    for (const int n : {34, 68, 136}) {
        Times first, edit, drag;
        double worst = 0, drag_miss = 0, length_error = 0;
        bool solved = true;
        int constraints = 0;
        const int rounds = n == 34 ? 40 : n == 68 ? 15 : 5;
        for (int round = 0; round < rounds; ++round) {
            Chain chain(n, 1000u + static_cast<unsigned>(round), 0);
            constraints = chain.constraints;
            double t = now_ms();
            solved &= chain.s.solve();
            first.ms.push_back(now_ms() - t);
            worst = std::max(worst, chain.error());
            // Change a length and an angle in the middle: everything after them moves.
            *chain.lengths[n / 2] += 5;
            *chain.angles[n / 3] += 0.15;
            t = now_ms();
            solved &= chain.s.solve();
            edit.ms.push_back(now_ms() - t);
            worst = std::max(worst, chain.error());
        }
        for (int round = 0; round < std::max(1, rounds / 5); ++round) {
            Chain chain(n, 2000u + static_cast<unsigned>(round), 3);
            solved &= chain.s.solve();
            GCS::Point &end = chain.lines.back().p2;
            const double x0 = *end.x, y0 = *end.y;
            double *tx = chain.s.fixed(x0), *ty = chain.s.fixed(y0);
            chain.s.system.addConstraintCoordinateX(end, tx, GCS::DefaultTemporaryConstraint);
            chain.s.system.addConstraintCoordinateY(end, ty, GCS::DefaultTemporaryConstraint);
            chain.s.system.declareUnknowns(chain.s.unknowns);
            chain.s.system.initSolution();
            for (int frame = 0; frame < 60; ++frame) { // the pointer moves once around a circle of radius 5 mm
                const double a = 2 * kPi * frame / 60;
                *tx = x0 + 5 * std::sin(a);
                *ty = y0 + 5 * (1 - std::cos(a));
                const double t = now_ms();
                const auto status = chain.s.system.solve();
                chain.s.system.applySolution();
                drag.ms.push_back(now_ms() - t);
                solved &= status == GCS::SolveStatus::Success || status == GCS::SolveStatus::Converged;
                drag_miss = std::max(drag_miss, std::hypot(*end.x - *tx, *end.y - *ty));
                for (std::size_t i = 0; i < chain.lines.size(); ++i) {
                    const auto &l = chain.lines[i];
                    length_error = std::max(length_error, std::abs(std::hypot(*l.p2.x - *l.p1.x, *l.p2.y - *l.p1.y) - *chain.lengths[i]));
                }
            }
        }
        std::printf("  %d constraints: first solve %.2f / %.2f ms, edit %.2f / %.2f ms, drag %.2f / %.2f ms per frame\n", constraints,
                    first.at(0.5), first.at(0.95), edit.at(0.5), edit.at(0.95), drag.at(0.5), drag.at(0.95));
        std::printf("      largest error %.1e mm; while dragging: lengths within %.1e mm, pointer followed within %.1e mm\n", worst,
                    length_error, drag_miss);
        check(solved && worst < 1e-6 && length_error < 1e-6 && drag_miss < 0.01, "correct with " + std::to_string(constraints) + " constraints");
        if (n == 34)
            check(first.at(0.95) < kFrameMs && edit.at(0.95) < kFrameMs && drag.at(0.95) < kFrameMs, "each solve fits in one frame");
    }
}

} // namespace

int main() {
    known_answers();
    bad_constraints();
    speed();
    std::printf("S5 %s\n", failures ? "FAILED" : "passed");
    return failures ? 1 : 0;
}
