// SPDX-License-Identifier: LGPL-2.1-or-later
// Is solving a sketch in small groups as correct as solving it whole, and how much faster is it?
#include "split_solver.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <random>
#include <thread>

using cad::sketch::SplitSolver;

namespace {

int failures = 0;

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

struct Dice {
    std::mt19937 engine;
    double between(double lo, double hi) { return lo + (hi - lo) * (engine() / 4294967295.0); }
    int below(int n) { return static_cast<int>(engine() % static_cast<unsigned>(n)); }
};

// A random, fully defined sketch: triangles from two lengths, lines from a length and an angle, level points, and loops of
// three lines that can only be solved together. Every second time a point is used, a copy with a "coincident" constraint
// is used instead, as in a sketch drawn by hand.
struct RandomSketch {
    SplitSolver s;
    std::vector<GCS::Point> points;
    std::vector<std::pair<double, double>> exact;
    std::vector<double *> lengths, angles;
    int tag = 0;
    Dice dice;

    explicit RandomSketch(unsigned seed) : dice{std::mt19937(seed)} {
        points.push_back(s.fixed_point(0, 0));
        exact.emplace_back(0, 0);
        new_point(30, 0);
        s.horizontal(use(0), use(1), ++tag);
        length(0, 1);
        const int count = 6 + dice.below(20);
        while (static_cast<int>(points.size()) < count) {
            const int last = static_cast<int>(points.size()) - 1, a = recent(last), kind = dice.below(10);
            int b = recent(last);
            while (b == a) b = dice.below(last + 1);
            const double heading = dice.between(-3.1, 3.1), size = dice.between(10, 40);
            const double x = exact[a].first + size * std::cos(heading), y = exact[a].second + size * std::sin(heading);
            const auto bend = [&](double px, double py, std::pair<double, double> p, std::pair<double, double> q) {
                const double ux = p.first - px, uy = p.second - py, vx = q.first - px, vy = q.second - py;
                return std::abs(ux * vy - uy * vx) / (std::hypot(ux, uy) * std::hypot(vx, vy) + 1e-9); // 0 = in line
            };
            if (kind < 4) {
                if (bend(x, y, exact[a], exact[b]) < 0.5) continue; // nearly flat triangles have no clear answer
                const int c = new_point(x, y);
                length(a, c), length(b, c);
            } else if (kind < 7) {
                if (std::hypot(exact[a].first - exact[b].first, exact[a].second - exact[b].second) < 3) continue;
                const int c = new_point(x, y);
                length(a, c), angle(b, a, a, c);
            } else if (kind < 8) {
                const int c = new_point(x, exact[b].second);
                if (std::abs(x - exact[a].first) < 0.5 * std::hypot(x - exact[a].first, exact[b].second - exact[a].second)) {
                    length(a, c), angle(b, a, a, c); // the level point would not be well defined
                    continue;
                }
                length(a, c), s.horizontal(use(b), use(c), ++tag);
            } else {
                const double h2 = heading + dice.between(-1, 1), s2 = dice.between(10, 40);
                const double x2 = exact[b].first + s2 * std::cos(h2), y2 = exact[b].second + s2 * std::sin(h2);
                const int c = new_point(x, y), d = new_point(x2, y2);
                length(a, c), length(b, d), length(c, d), angle(a, c, b, d);
            }
        }
    }
    int recent(int last) { return std::max(0, last - dice.below(5)); }
    int new_point(double x, double y) {
        exact.emplace_back(x, y);
        points.push_back(s.point(x + dice.between(-1, 1), y + dice.between(-1, 1)));
        return static_cast<int>(points.size()) - 1;
    }
    GCS::Point use(int i) {
        if (dice.below(2)) return points[i];
        const GCS::Point copy = s.point(exact[i].first + dice.between(-1, 1), exact[i].second + dice.between(-1, 1));
        s.coincident(points[i], copy, ++tag);
        return copy;
    }
    void length(int a, int b) {
        lengths.push_back(s.fixed(std::hypot(exact[a].first - exact[b].first, exact[a].second - exact[b].second)));
        s.distance(use(a), use(b), lengths.back(), ++tag);
    }
    void angle(int a, int b, int c, int d) {
        const double first = std::atan2(exact[b].second - exact[a].second, exact[b].first - exact[a].first);
        const double second = std::atan2(exact[d].second - exact[c].second, exact[d].first - exact[c].first);
        angles.push_back(s.fixed(second - first));
        s.angle(use(a), use(b), use(c), use(d), angles.back(), ++tag);
    }
    std::vector<std::pair<double, double>> positions() const {
        std::vector<std::pair<double, double>> out;
        for (const auto &p : points) out.emplace_back(*p.x, *p.y);
        return out;
    }
};

double distance(const std::vector<std::pair<double, double>> &a, const std::vector<std::pair<double, double>> &b) {
    double worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::hypot(a[i].first - b[i].first, a[i].second - b[i].second));
    return worst;
}

void random_sketches(int count) {
    std::atomic<int> next{0}, first_wrong{0}, whole_first_wrong{0}, compared{0}, impossible{0}, split_other{0}, whole_other{0}, split_failed{0}, whole_failed{0},
        fell_back{0}, step_failed{0}, step_other{0}, step_us{0}, not_repeatable{0}, repeats{0}, repeats_missed{0}, conflicts{0}, conflicts_missed{0};
    std::vector<std::thread> workers;
    for (int w = 0; w < 12; ++w)
        workers.emplace_back([&] {
            for (int i; (i = next++) < count;) {
                const auto seed = static_cast<unsigned>(i);
                RandomSketch split(seed), whole(seed), reference(seed), stepped(seed);
                first_wrong += !split.s.solve().solved || distance(split.positions(), split.exact) > 1e-6;
                const bool whole_ok = whole.s.solve_whole().solved && distance(whole.positions(), whole.exact) < 1e-6;
                whole_first_wrong += !whole_ok;
                if (!whole_ok || !reference.s.solve_whole().solved || distance(split.positions(), split.exact) > 1e-6 || !stepped.s.solve().solved) continue;

                // Change up to three dimensions by up to 30% or half a radian.
                Dice dice{std::mt19937(seed + 1000000)};
                struct Edit {
                    bool angle;
                    std::size_t index;
                    double change;
                };
                std::vector<Edit> edits;
                for (int k = 1 + dice.below(3); k > 0; --k) {
                    const bool angle = !split.angles.empty() && dice.below(3) == 0;
                    const std::size_t index = dice.engine() % (angle ? split.angles.size() : split.lengths.size());
                    edits.push_back({angle, index, angle ? dice.between(-0.5, 0.5) : *split.lengths[index] * dice.between(-0.3, 0.3)});
                }
                const auto apply = [&](RandomSketch &s, double part) {
                    for (const Edit &e : edits) *(e.angle ? s.angles : s.lengths)[e.index] += e.change * part;
                };
                bool possible = true;
                for (int step = 0; step < 30 && possible; ++step) {
                    const auto before = reference.positions();
                    apply(reference, 1.0 / 30);
                    possible = reference.s.solve_whole().solved && distance(before, reference.positions()) < 25;
                }
                if (!possible) {
                    ++impossible; // for example, a side longer than the other two together
                    continue;
                }
                ++compared;
                apply(split, 1), apply(whole, 1);
                const auto a = split.s.solve();
                const auto b = whole.s.solve_whole();
                std::vector<std::pair<double *, double>> targets;
                const double before = now_ms();
                for (const Edit &e : edits) { // several edits can hit the same dimension
                    double *value = (e.angle ? stepped.angles : stepped.lengths)[e.index];
                    const auto same = std::find_if(targets.begin(), targets.end(), [&](const auto &t) { return t.first == value; });
                    if (same == targets.end()) targets.emplace_back(value, *value + e.change);
                    else same->second += e.change;
                }
                const auto c = stepped.s.change(targets);
                step_us += static_cast<int>(1000 * (now_ms() - before));
                step_failed += !c.solved;
                step_other += c.solved && distance(stepped.positions(), reference.positions()) > 1e-5;
                fell_back += a.whole;
                // The same sketch and the same edits must give exactly the same numbers again.
                RandomSketch again(seed);
                again.s.solve();
                for (const Edit &e : edits) *(e.angle ? again.angles : again.lengths)[e.index] += e.change;
                again.s.solve();
                not_repeatable += again.positions() != split.positions();
                split_failed += !a.solved;
                whole_failed += !b.solved;
                split_other += a.solved && distance(split.positions(), reference.positions()) > 1e-5;
                whole_other += b.solved && distance(whole.positions(), reference.positions()) > 1e-5;

                // One constraint too many: first one that agrees with the sketch, then one that does not.
                const auto p = split.positions();
                const std::size_t last = p.size() - 1, other = dice.engine() % last;
                const double length = std::hypot(p[last].first - p[other].first, p[last].second - p[other].second);
                if (!a.solved || length < 1) continue;
                double *extra = split.s.fixed(length);
                split.s.distance(split.points[last], split.points[other], extra, 9999);
                ++repeats;
                repeats_missed += !split.s.solve().solved || split.s.analyse().repeated.empty();
                *extra += 5;
                ++conflicts;
                const auto conflict = split.s.solve();
                conflicts_missed += conflict.solved || conflict.problem.empty();
            }
        });
    for (auto &w : workers) w.join();
    std::printf("Random sketches: %d; first solve ends elsewhere: %d in groups, %d whole\n", count, first_wrong.load(), whole_first_wrong.load());
    std::printf("Changed dimensions: %d compared with 30 small steps, %d changes were impossible\n", compared.load(), impossible.load());
    std::printf("  in groups: %d failed, %d jumped to another solution (%d solved whole after all)\n", split_failed.load(), split_other.load(), fell_back.load());
    std::printf("  whole:     %d failed, %d jumped to another solution\n", whole_failed.load(), whole_other.load());
    std::printf("  in groups, 10 steps: %d failed, %d jumped to another solution; %.2f ms on average\n", step_failed.load(), step_other.load(),
                step_us.load() / 1000.0 / std::max(1, compared.load()));
    std::printf("Different numbers when done again: %d\n", not_repeatable.load());
    std::printf("Repeated constraints: %d, not noticed: %d; contradictions: %d, not noticed: %d\n", repeats.load(), repeats_missed.load(), conflicts.load(),
                conflicts_missed.load());
    failures += not_repeatable > 0 || first_wrong > 1.2 * whole_first_wrong || split_failed + split_other > whole_failed + whole_other || step_failed + step_other > compared / 200 || repeats_missed > 0 || conflicts_missed > 0;
}

// A long outline: each line has a length and an angle to the one before. The answer follows from trigonometry.
struct Chain {
    SplitSolver s;
    std::vector<GCS::Point> from, to;
    std::vector<double *> lengths, angles;
    int tag = 0;
    Chain(int n, unsigned seed, int free_joints) {
        Dice dice{std::mt19937(seed)};
        static constexpr double arm[3] = {1.0, -1.4, 1.2}; // keeps the freely moving end bent
        for (int i = 0; i < n; ++i) {
            lengths.push_back(s.fixed(std::round(dice.between(10, 30))));
            angles.push_back(s.fixed(i >= n - 3 ? arm[i - (n - 3)] : dice.between(-0.9, 0.9)));
        }
        const auto exact = expected();
        const auto drawn = [&](int i) { return s.point(exact[i].first + dice.between(-1, 1), exact[i].second + dice.between(-1, 1)); };
        const GCS::Point o = s.fixed_point(0, 0), x = s.fixed_point(1, 0);
        for (int i = 0; i < n; ++i) {
            from.push_back(drawn(i)), to.push_back(drawn(i + 1));
            s.coincident(i ? to[i - 1] : o, from[i], ++tag);
            s.distance(from[i], to[i], lengths[i], ++tag);
            if (i < n - free_joints) s.angle(i ? from[i - 1] : o, i ? to[i - 1] : x, from[i], to[i], angles[i], ++tag);
        }
    }
    std::vector<std::pair<double, double>> expected() const {
        std::vector<std::pair<double, double>> out{{0, 0}};
        double heading = 0;
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            heading += *angles[i];
            out.emplace_back(out.back().first + *lengths[i] * std::cos(heading), out.back().second + *lengths[i] * std::sin(heading));
        }
        return out;
    }
    double error() const {
        const auto e = expected();
        double worst = 0;
        for (std::size_t i = 0; i < to.size(); ++i) worst = std::max(worst, std::hypot(*to[i].x - e[i + 1].first, *to[i].y - e[i + 1].second));
        return worst;
    }
};

double at(std::vector<double> v, double share) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(share * static_cast<double>(v.size())))];
}

void speed() {
    std::printf("\n%12s %22s %24s %24s %20s\n", "Constraints", "whole: solve / edit", "groups: solve / edit", "drag, middle / slowest", "groups / largest");
    for (const int n : {34, 68, 136, 400}) {
        std::vector<double> whole_first, whole_edit, first, edit, drag;
        double worst = 0, length_error = 0, miss = 0;
        bool good = true;
        int constraints = 0, out_of_reach = 0;
        std::size_t groups = 0, largest = 0;
        for (unsigned round = 0; round < (n > 100 ? 5u : 15u); ++round) {
            for (const bool in_groups : {false, true}) {
                if (!in_groups && n > 200) continue; // takes seconds
                Chain chain(n, 1000 + round, 0);
                constraints = chain.tag;
                double t = now_ms();
                good &= (in_groups ? chain.s.solve() : chain.s.solve_whole()).solved;
                (in_groups ? first : whole_first).push_back(now_ms() - t);
                worst = std::max(worst, chain.error());
                *chain.lengths[n / 2] += 5;
                *chain.angles[n / 3] += 0.15;
                t = now_ms();
                const auto r = in_groups ? chain.s.solve() : chain.s.solve_whole();
                (in_groups ? edit : whole_edit).push_back(now_ms() - t);
                good &= r.solved && !r.whole;
                worst = std::max(worst, chain.error());
                groups = chain.s.groups(), largest = chain.s.largest_group();
            }
            Chain chain(n, 2000 + round, 3);
            good &= chain.s.solve().solved && chain.s.freedom() == 3;
            const GCS::Point end = chain.to.back();
            const double x0 = *end.x, y0 = *end.y;
            // Three links turn freely around the last fixed joint. Their lengths limit where the end can go.
            const GCS::Point pivot = chain.to[static_cast<std::size_t>(n) - 4];
            double reach = 0, longest = 0;
            for (int i = n - 3; i < n; ++i) reach += *chain.lengths[i], longest = std::max(longest, *chain.lengths[i]);
            good &= !chain.s.start_drag(chain.to[1]); // fully defined, so it must not move
            good &= chain.s.start_drag(end);
            for (int frame = 1; frame <= 60; ++frame) { // the pointer moves once around a circle of radius 5 mm
                const double a = 2 * 3.14159265358979 * frame / 60, x = x0 + 5 * std::sin(a), y = y0 + 5 * (1 - std::cos(a));
                const double t = now_ms();
                good &= chain.s.drag_to(x, y);
                drag.push_back(now_ms() - t);
                const double far = std::hypot(x - *pivot.x, y - *pivot.y);
                const double unavoidable = std::max({0.0, far - reach, 2 * longest - reach - far});
                out_of_reach += unavoidable > 0;
                const double extra = std::hypot(*end.x - x, *end.y - y) - unavoidable;
                if (extra > 0.01) std::printf("  round %u, step %d: %.3f mm from the pointer, distance %.3f, reach %.3f\n", round, frame, extra, far, reach);
                miss = std::max(miss, extra);
                for (std::size_t i = 0; i < chain.to.size(); ++i)
                    length_error = std::max(length_error, std::abs(std::hypot(*chain.to[i].x - *chain.from[i].x, *chain.to[i].y - *chain.from[i].y) - *chain.lengths[i]));
            }
        }
        std::printf("%12d ", constraints);
        if (whole_first.empty()) std::printf("%22s", "not measured");
        else std::printf("%10.1f / %6.1f ms", at(whole_first, 0.5), at(whole_edit, 0.5));
        std::printf(" %12.2f / %6.2f ms %12.2f / %6.2f ms %12zu / %zu\n", at(first, 0.5), at(edit, 0.5), at(drag, 0.5), at(drag, 1), groups, largest);
        std::printf("%12s largest error %.0e mm; while dragging: lengths within %.0e mm, pointer followed within %.0e mm (%d of %zu steps out of reach)\n", "", worst, length_error, miss, out_of_reach, drag.size());
        const bool ok = good && worst < 1e-6 && length_error < 1e-6 && miss < 0.01 && at(edit, 0.95) < 16.7 && at(drag, 0.95) < 16.7;
        if (!ok) std::puts("  FAIL"), ++failures;
    }
}

} // namespace

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 1024);
    random_sketches(argc > 1 ? std::atoi(argv[1]) : 1000);
    speed();
    std::printf("\n%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
