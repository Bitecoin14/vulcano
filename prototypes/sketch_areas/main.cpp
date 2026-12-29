// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Are the areas between crossing lines right (step 0 of M3.1, question 3)? Random sketches are checked in three ways that share nothing
// with the code that finds the areas:
//  1. Euler's formula for corners, pieces and areas.
//  2. Points: each lies in at most one area, and the share of points in an area gives its size.
//  3. Short steps: whoever walks from one point to another without crossing a line is still in the same area.
#include "areas.hpp"
#include "error.hpp"
#include "perf.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <numbers>
#include <random>
#include <thread>

using namespace cad::sketch;

namespace {

constexpr double pi = std::numbers::pi;

struct Dice {
    std::mt19937 engine;
    double between(double lo, double hi) { return lo + (hi - lo) * (engine() / 4294967295.0); }
    int below(int n) { return static_cast<int>(engine() % static_cast<unsigned>(n)); }
};

Shape line(const std::string &name, Point2 a, Point2 b) { return {name, Kind::Line, {a.x, a.y, b.x, b.y}}; }
Shape arc(const std::string &name, Point2 c, double r, double from, double to, bool clockwise) {
    return {name, Kind::Arc, {c.x, c.y, c.x + r * std::cos(from), c.y + r * std::sin(from), c.x + r * std::cos(to), c.y + r * std::sin(to), r}, false, clockwise};
}

// Shapes of all kinds. Half of the sketches use round numbers, where lines often meet in one point, touch circles, or end on each other,
// as in sketches made by people.
std::vector<Shape> random_sketch(unsigned seed) {
    Dice dice{std::mt19937(seed)};
    const bool grid = seed % 2;
    const int count = 3 + dice.below(18);
    const auto value = [&](double lo, double hi) { return grid ? 5 * std::round(dice.between(lo, hi) / 5) : dice.between(lo, hi); };
    const auto point = [&] { return Point2{value(-50, 50), value(-50, 50)}; };
    std::vector<Shape> out;
    std::vector<Point2> used;
    const auto end = [&] { // often where another shape already ends
        const Point2 p = !used.empty() && dice.below(3) == 0 ? used[static_cast<std::size_t>(dice.below(static_cast<int>(used.size())))] : point();
        used.push_back(p);
        return p;
    };
    for (int i = 0; i < count; ++i) {
        const std::string name = "s" + std::to_string(i);
        const int kind = dice.below(10);
        if (kind < 4) {
            const Point2 a = end(), b = end();
            if (distance(a, b) > 1) out.push_back(line(name, a, b));
        } else if (kind < 6) {
            const Point2 c = point();
            out.push_back({name, Kind::Circle, {c.x, c.y, grid ? 5.0 * (1 + dice.below(6)) : dice.between(1, 35)}});
        } else if (kind < 8) {
            const double from = grid ? dice.below(8) * pi / 4 : dice.between(-pi, pi), turn = grid ? (1 + dice.below(7)) * pi / 4 : dice.between(0.2, 6.1);
            out.push_back(arc(name, point(), grid ? 5.0 * (1 + dice.below(6)) : dice.between(2, 35), from, from + turn, dice.below(2)));
        } else if (kind < 9) { // a rectangle
            const Point2 a = point();
            const Point2 b{a.x + value(5, 60), a.y + value(5, 60)};
            const Point2 corner[] = {a, {b.x, a.y}, b, {a.x, b.y}};
            for (int k = 0; k < 4; ++k) out.push_back(line(name + "_" + std::to_string(k), corner[k], corner[(k + 1) % 4])), used.push_back(corner[k]);
        } else { // a circle and a line that touches it
            const Point2 c = point();
            const double r = grid ? 5.0 * (1 + dice.below(5)) : dice.between(2, 30), a = grid ? dice.below(8) * pi / 4 : dice.between(-pi, pi);
            const Point2 t{c.x + r * std::cos(a), c.y + r * std::sin(a)}, d{-std::sin(a), std::cos(a)};
            const double before = dice.between(1, 30), after = dice.between(1, 30);
            out.push_back({name + "_c", Kind::Circle, {c.x, c.y, r}});
            out.push_back(line(name + "_t", {t.x - d.x * before, t.y - d.y * before}, {t.x + d.x * after, t.y + d.y * after}));
        }
    }
    return out;
}

// How often a loop goes round a point, by adding up the angles under which its edges are seen. An arc is seen like its chord, except
// from between the two, where one full turn is missing.
double turns(const Loop &loop, Point2 p) {
    double sum = 0;
    for (const Edge &e : loop) {
        const bool in_circle = e.kind != Kind::Line && (p.x - e.centre.x) * (p.x - e.centre.x) + (p.y - e.centre.y) * (p.y - e.centre.y) < e.radius * e.radius;
        if (e.kind == Kind::Circle) {
            if (in_circle) sum += e.left_turn ? 2 * pi : -2 * pi;
            continue;
        }
        const Point2 u{e.from.x - p.x, e.from.y - p.y}, v{e.to.x - p.x, e.to.y - p.y};
        sum += std::atan2(u.x * v.y - u.y * v.x, u.x * v.x + u.y * v.y);
        if (!in_circle) continue;
        const double side = (e.to.x - e.from.x) * (p.y - e.from.y) - (e.to.y - e.from.y) * (p.x - e.from.x);
        if (e.left_turn && side < 0) sum += 2 * pi; // a left turn lies on the right of its chord
        if (!e.left_turn && side > 0) sum -= 2 * pi;
    }
    return sum / (2 * pi);
}
bool inside(const Patch &patch, Point2 p) {
    double sum = turns(patch.region.outer, p);
    for (const Loop &hole : patch.region.holes) sum += turns(hole, p);
    return std::round(sum) == 1;
}

// Does the straight way from p to q meet one of the drawn shapes? "Unclear" near ends and where it only touches.
enum class Way { Free, Blocked, Unclear };
Way way(const std::vector<Shape> &shapes, Point2 p, Point2 q) {
    const double dx = q.x - p.x, dy = q.y - p.y, size = std::hypot(dx, dy);
    Way out = Way::Free;
    for (const Shape &s : shapes) {
        std::vector<double> at; // on the way, 0 to 1
        if (s.kind == Kind::Line) {
            const Point2 a = s.point(0), b = s.point(1);
            const double ex = b.x - a.x, ey = b.y - a.y, across = dx * ey - dy * ex, length = std::hypot(ex, ey);
            if (std::abs(across) < 1e-6 * size * length) return Way::Unclear;
            const double t = ((a.x - p.x) * ey - (a.y - p.y) * ex) / across, u = ((a.x - p.x) * dy - (a.y - p.y) * dx) / across;
            if (std::abs(u) * length < 1e-4 || std::abs(u - 1) * length < 1e-4) return Way::Unclear;
            if (u > 0 && u < 1) at.push_back(t);
        } else {
            const Point2 c = s.point(0);
            const double r = s.at.back(), fx = p.x - c.x, fy = p.y - c.y, b = (fx * dx + fy * dy) / size, disc = b * b - (fx * fx + fy * fy - r * r);
            if (std::abs(disc) < 1e-5) return Way::Unclear;
            if (disc < 0) continue;
            for (const double t : {-b - std::sqrt(disc), -b + std::sqrt(disc)}) {
                if (s.kind == Kind::Arc) {
                    const Point2 a = s.point(1), z = s.point(2), x{p.x + dx / size * t, p.y + dy / size * t};
                    const double side = (z.x - a.x) * (x.y - a.y) - (z.y - a.y) * (x.x - a.x);
                    if (std::abs(side) < 1e-3) return Way::Unclear;
                    if ((side < 0) == s.clockwise) continue; // the other part of the circle
                }
                at.push_back(t / size);
            }
        }
        for (const double t : at) {
            if (std::abs(t) * size < 1e-4 || std::abs(t - 1) * size < 1e-4) return Way::Unclear;
            if (t > 0 && t < 1) out = Way::Blocked;
        }
    }
    return out;
}

// Returns what is wrong, or nothing.
std::string check(const std::vector<Shape> &shapes, unsigned seed, int points, std::size_t &found, std::size_t &steps, std::size_t &pinched) {
    Counted counted;
    const std::vector<Patch> patches = find_areas(shapes, counted);
    found = patches.size();
    for (const Patch &p : patches) pinched += p.pinched;
    if (counted.corners + patches.size() != counted.pieces + counted.parts) return "Euler's formula does not hold";
    double low = 1e9, high = -1e9; // the same square for both directions
    for (const Shape &s : shapes)
        for (std::size_t k = 0; k + 1 < s.at.size(); ++k) {
            const double r = s.kind == Kind::Line ? 0 : s.at.back();
            low = std::min(low, s.at[k] - r), high = std::max(high, s.at[k] + r);
        }
    const double size = high - low;
    Dice dice{std::mt19937(seed + 77)};
    std::vector<std::size_t> hits(patches.size(), 0);
    const auto where = [&](Point2 p) {
        int out = -1;
        for (std::size_t i = 0; i < patches.size(); ++i) {
            if (!inside(patches[i], p)) continue;
            if (out >= 0) return -2;
            out = static_cast<int>(i);
        }
        return out;
    };
    for (int i = 0; i < points; ++i) {
        const Point2 p{dice.between(low, high), dice.between(low, high)};
        const int here = where(p);
        if (here == -2) return "a point lies in two areas";
        if (here >= 0) ++hits[static_cast<std::size_t>(here)];
        if (i % 4) continue;
        const double a = dice.between(-pi, pi), far = dice.between(0.5, 15);
        const Point2 q{p.x + far * std::cos(a), p.y + far * std::sin(a)};
        if (way(shapes, p, q) != Way::Free) continue;
        ++steps;
        if (where(q) != here) return "two points without a line between them lie in different areas";
    }
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const double share = patches[i].area / (size * size), n = points, seen = static_cast<double>(hits[i]) / n;
        // Three curves can really enclose a tiny area by chance, but two that only touch must not.
        if (!(patches[i].area > (patches[i].region.outer.size() == 2 ? 1e-6 : 0))) return "an area is nothing but rounding";
        if (std::abs(seen - share) > 6 * std::sqrt(share * (1 - share) / n) + 6 / n) return "an area of " + std::to_string(patches[i].area) + " mm2 is " + std::to_string(seen * size * size) + " mm2 by counting points";
    }
    return {};
}

// A refusal is right if points one after the other on one of the two named shapes lie on the other one too.
bool really_overlap(const std::vector<Shape> &shapes, const std::string &message) {
    const auto on = [](const Shape &s, Point2 p) {
        if (s.kind == Kind::Line) {
            const Point2 a = s.point(0), b = s.point(1);
            const double ex = b.x - a.x, ey = b.y - a.y, t = std::clamp(((p.x - a.x) * ex + (p.y - a.y) * ey) / (ex * ex + ey * ey), 0.0, 1.0);
            return std::hypot(a.x + t * ex - p.x, a.y + t * ey - p.y) < 2e-6;
        }
        const Point2 c = s.point(0);
        if (std::abs(std::hypot(p.x - c.x, p.y - c.y) - s.at.back()) > 2e-6) return false;
        if (s.kind == Kind::Circle) return true;
        const Point2 a = s.point(1), z = s.point(2);
        const double side = (z.x - a.x) * (p.y - a.y) - (z.y - a.y) * (p.x - a.x);
        return s.clockwise ? side > -1e-6 : side < 1e-6;
    };
    std::vector<const Shape *> named;
    for (const Shape &s : shapes)
        if (message.starts_with(s.name + " and ") || message.find(" and " + s.name + " lie") != std::string::npos) named.push_back(&s);
    if (named.size() != 2) return false;
    for (int i = 0; i < 2; ++i) {
        const Shape &s = *named[i], &other = *named[1 - i];
        int together = 0;
        for (int k = 0; k <= 5000; ++k) {
            Point2 p;
            if (s.kind == Kind::Line) p = {s.at[0] + (s.at[2] - s.at[0]) * k / 5000, s.at[1] + (s.at[3] - s.at[1]) * k / 5000};
            else {
                p = {s.at[0] + s.at.back() * std::cos(2 * pi * k / 5000), s.at[1] + s.at.back() * std::sin(2 * pi * k / 5000)};
                if (!on(s, p)) continue;
            }
            together = on(other, p) ? together + 1 : 0;
            if (together == 5) return true;
        }
    }
    return false;
}

// Known answers.
int by_hand() {
    int wrong = 0;
    const auto expect = [&](const char *what, const std::vector<Shape> &shapes, std::vector<double> sizes) {
        std::vector<double> out;
        for (const Patch &p : find_areas(shapes)) out.push_back(p.area);
        std::sort(out.begin(), out.end()), std::sort(sizes.begin(), sizes.end());
        bool same = out.size() == sizes.size();
        for (std::size_t i = 0; same && i < out.size(); ++i) same = std::abs(out[i] - sizes[i]) < 1e-9 * std::max(1.0, sizes[i]);
        std::printf("  %-52s %zu areas%s\n", what, out.size(), same ? "" : "  WRONG");
        wrong += !same;
    };
    const auto rectangle = [](const std::string &n, double x, double y, double w, double h) {
        return std::vector<Shape>{line(n + "1", {x, y}, {x + w, y}), line(n + "2", {x + w, y}, {x + w, y + h}), line(n + "3", {x + w, y + h}, {x, y + h}), line(n + "4", {x, y + h}, {x, y})};
    };
    const auto with = [](std::vector<Shape> a, const std::vector<Shape> &b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    };
    const auto circle = [](const std::string &n, double x, double y, double r) { return Shape{n, Kind::Circle, {x, y, r}}; };
    const auto r = rectangle("r", 0, 0, 40, 20);
    expect("rectangle", r, {800});
    expect("rectangle with a line across it", with(r, {line("x", {10, -5}, {10, 25})}), {200, 600});
    expect("rectangle with a line that ends inside", with(r, {line("x", {10, -5}, {10, 15})}), {800});
    expect("rectangle with a line from corner to corner", with(r, {line("x", {0, 0}, {40, 20})}), {400, 400});
    expect("rectangle with both diagonals", with(r, {line("x", {0, 0}, {40, 20}), line("y", {0, 20}, {40, 0})}), {200, 200, 200, 200});
    expect("rectangle with a circle inside", with(r, {circle("c", 20, 10, 5)}), {800 - 25 * pi, 25 * pi});
    expect("rectangle with a circle on its edge", with(r, {circle("c", 20, 0, 5)}), {800 - 12.5 * pi, 12.5 * pi, 12.5 * pi});
    expect("rectangle with a circle that touches it inside", with(r, {circle("c", 20, 5, 5)}), {800 - 25 * pi, 25 * pi});
    expect("rectangle with a circle that touches it outside", with(r, {circle("c", 20, -5, 5)}), {800, 25 * pi});
    const double lens = 2 * 100 * std::acos(0.5) - 5 * std::sqrt(300.0); // two circles of radius 10, 10 apart
    expect("two circles that cross", {circle("a", 0, 0, 10), circle("b", 10, 0, 10)}, {lens, 100 * pi - lens, 100 * pi - lens});
    expect("three circles inside each other", {circle("a", 0, 0, 10), circle("b", 0, 0, 5), circle("c", 1, 0, 2)}, {75 * pi, 21 * pi, 4 * pi});
    expect("a circle that touches one inside it", {circle("a", 0, 0, 10), circle("b", 5, 0, 5)}, {75 * pi, 25 * pi});
    expect("a slot with a square on the line between its ends", with({line("l", {0, -10}, {50, -10}), arc("m", {50, 0}, 10, -pi / 2, pi / 2, false), line("n", {50, 10}, {0, 10}), arc("o", {0, 0}, 10, pi / 2, 3 * pi / 2, false)}, rectangle("q", 45, -5, 10, 10)), {900 + 100 * pi, 100});
    expect("two crossing lines", {line("a", {0, 0}, {10, 10}), line("b", {0, 10}, {10, 0})}, {});
    return wrong;
}

// 200 shapes that cross each other often. The limit in the plan is 20 ms.
bool speed() {
    Dice dice{std::mt19937(5)};
    std::vector<Shape> shapes;
    for (int i = 0; i < 200; ++i) {
        const Point2 p{dice.between(0, 200), dice.between(0, 200)};
        if (i % 2) shapes.push_back({"c" + std::to_string(i), Kind::Circle, {p.x, p.y, dice.between(5, 25)}});
        else shapes.push_back(line("l" + std::to_string(i), p, {p.x + dice.between(-60, 60), p.y + dice.between(-60, 60)}));
    }
    std::vector<double> ms;
    std::size_t count = 0;
    for (int i = 0; i < 30; ++i) {
        const auto start = cad::perf::now_ns();
        count = find_areas(shapes).size();
        ms.push_back(static_cast<double>(cad::perf::now_ns() - start) / 1e6);
    }
    std::sort(ms.begin(), ms.end());
    std::printf("Speed: 200 shapes with %zu areas in %.2f ms (slowest of 30: %.2f ms, limit 20 ms)\n", count, ms[15], ms.back());
    return ms[15] < 20;
}

} // namespace

int main(int argc, char **argv) {
    const bool only_speed = argc > 1 && std::strcmp(argv[1], "speed") == 0;
    if (only_speed) return speed() ? 0 : 1;
    std::printf("Known answers:\n");
    int wrong = by_hand();
    const int first = argc > 1 ? std::atoi(argv[1]) : 1, last = argc > 1 ? first : 1180, points = argc > 2 ? std::atoi(argv[2]) : 20000; // about 1,000 are not refused
    std::atomic<int> next{first}, right{0}, refused{0};
    std::atomic<std::size_t> areas{0}, steps{0}, pinched{0};
    std::mutex print;
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); ++t)
        threads.emplace_back([&] {
            for (int seed; (seed = next++) <= last;) {
                std::string text;
                std::size_t found = 0, free = 0, tight = 0;
                const std::vector<Shape> shapes = random_sketch(static_cast<unsigned>(seed));
                try {
                    text = check(shapes, static_cast<unsigned>(seed), points, found, free, tight);
                } catch (const cad::Error &e) {
                    if (really_overlap(shapes, e.what())) {
                        ++refused;
                        continue;
                    }
                    text = std::string("wrongly refused: ") + e.what();
                }
                areas += found, steps += free, pinched += tight;
                if (text.empty()) ++right;
                else {
                    const std::lock_guard lock(print);
                    std::printf("Sketch %d: %s\n", seed, text.c_str());
                }
            }
        });
    for (std::thread &t : threads) t.join();
    std::printf("Random sketches: %d right, %d refused because shapes lie on each other, %d wrong. %zu areas (%zu pinched), %d points each, %zu free ways\n", right.load(), refused.load(),
                last - first + 1 - right - refused, areas.load(), pinched.load(), points, steps.load());
    wrong += last - first + 1 - right - refused;
    std::printf("\nAreas %s\n", wrong ? "FAILED" : "PASSED");
    return wrong ? 1 : 0;
}
