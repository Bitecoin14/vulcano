// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Sketches, compared with answers worked out by hand, and random sketches whose exact shape is known beforehand.
#include "error.hpp"
#include "profile.hpp"
#include "sketch.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
using namespace cad::sketch;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::WithinAbs;
using std::numbers::pi;

namespace {

Shape line(const std::string &name, double x0, double y0, double x1, double y1) { return {name, Kind::Line, {x0, y0, x1, y1}}; }
Shape circle(const std::string &name, double x, double y, double r) { return {name, Kind::Circle, {x, y, r}}; }
Shape arc(const std::string &name, Point2 c, Point2 from, Point2 to, bool clockwise = false) {
    return {name, Kind::Arc, {c.x, c.y, from.x, from.y, to.x, to.y, std::hypot(from.x - c.x, from.y - c.y)}, false, clockwise};
}
Constraint rule(Rule r, std::vector<std::string> of, double value = 0, std::string name = "") {
    static int number = 0;
    return {name.empty() ? "c" + std::to_string(++number) : name, r, std::move(of), value};
}

const Shape &find(const Solution &s, const std::string &name) {
    return *std::find_if(s.shapes.begin(), s.shapes.end(), [&](const Shape &x) { return x.name == name; });
}
void near(Point2 p, double x, double y) {
    CHECK_THAT(p.x, WithinAbs(x, 1e-8));
    CHECK_THAT(p.y, WithinAbs(y, 1e-8));
}

std::string message(const Drawing &d, const Memory &m = {}) {
    try {
        solve(d, m);
    } catch (const Error &e) {
        return e.what();
    }
    return "(solved)";
}

} // namespace

TEST_CASE("Sketches match answers worked out by hand", "[sketch]") {
    SECTION("a badly drawn rectangle") {
        const Drawing d{{line("a", 1, -2, 37, 3), line("b", 37, 3, 44, 22), line("c", 44, 22, -3, 28), line("d", -3, 28, 1, -2)},
                        {rule(Rule::Coincident, {"a.end", "b.start"}), rule(Rule::Coincident, {"b.end", "c.start"}), rule(Rule::Coincident, {"c.end", "d.start"}), rule(Rule::Coincident, {"d.end", "a.start", "origin"}),
                         rule(Rule::Horizontal, {"a", "c"}), rule(Rule::Vertical, {"b", "d"}), rule(Rule::Distance, {"a"}, 40), rule(Rule::Distance, {"a", "c"}, 25)}};
        const Solution s = solve(d);
        CHECK(s.freedom == 0);
        CHECK(s.loose.empty());
        CHECK(s.repeated.empty());
        near(find(s, "c").point(0), 40, 25);
        near(find(s, "c").point(1), 0, 25);
        CHECK_THAT(measure(find_profile(s.shapes)).area, WithinAbs(1000, 1e-6));
    }
    SECTION("a triangle with sides 30, 40 and 50 has a right angle") {
        const Drawing d{{line("a", 0, 0, 27, 1), line("b", 27, 1, 3, 35), line("c", 3, 35, 0, 0)},
                        {rule(Rule::Coincident, {"a.end", "b.start"}), rule(Rule::Coincident, {"b.end", "c.start"}), rule(Rule::Coincident, {"c.end", "a.start", "origin"}), rule(Rule::Horizontal, {"a"}),
                         rule(Rule::Distance, {"a"}, 30), rule(Rule::Distance, {"b"}, 50), rule(Rule::Distance, {"c"}, 40)}};
        near(find(solve(d), "c").point(0), 0, 40);
    }
    SECTION("angles at a corner, whichever way the lines were drawn") {
        for (const bool turned : {false, true}) {
            const Drawing d{{line("a", 0, 0, 20, 0), turned ? line("b", 12, 9, 0, 0) : line("b", 0, 0, 12, 9)},
                            {rule(Rule::Coincident, {"a.start", turned ? "b.end" : "b.start", "origin"}), rule(Rule::Horizontal, {"a"}), rule(Rule::Distance, {"a"}, 20), rule(Rule::Distance, {"b"}, 10),
                             rule(Rule::Angle, {"a", "b"}, pi / 3)}};
            const Solution s = solve(d);
            CHECK(s.freedom == 0);
            near(find(s, "b").point(turned ? 0 : 1), 5, 5 * std::sqrt(3));
        }
    }
    SECTION("an angle to the x axis goes counter-clockwise") {
        const Solution s = solve({{line("a", 0, 0, -9, -1)}, {rule(Rule::Coincident, {"a.start", "origin"}), rule(Rule::Angle, {"a"}, 210 * pi / 180), rule(Rule::Distance, {"a"}, 10)}});
        near(find(s, "a").point(1), -5 * std::sqrt(3), -5);
    }
    SECTION("a circle in a corner touches both axes, and a second one touches the first") {
        const Drawing d{{circle("big", 9, 6, 5), circle("small", 22, 4, 4)},
                        {rule(Rule::Radius, {"big"}, 7), rule(Rule::Diameter, {"small"}, 10), rule(Rule::Tangent, {"big", "x_axis"}), rule(Rule::Tangent, {"y_axis", "big"}), rule(Rule::Tangent, {"big", "small"}),
                         rule(Rule::Tangent, {"small", "x_axis"})}};
        const Solution s = solve(d);
        CHECK(s.freedom == 0);
        near(find(s, "big").point(0), 7, 7);
        near(find(s, "small").point(0), 7 + 2 * std::sqrt(35.0), 5); // centres 12 apart, heights 7 and 5
    }
    SECTION("a slot: two lines joined smoothly by two arcs") {
        Drawing d{{line("a", 0, 0, 30, 1), arc("r", {30, 6}, {30, 1}, {31, 11}), line("b", 31, 11, 1, 9), arc("l", {1, 5}, {1, 9}, {0, 0})},
                        {rule(Rule::Coincident, {"a.end", "r.start"}), rule(Rule::Coincident, {"r.end", "b.start"}), rule(Rule::Coincident, {"b.end", "l.start"}), rule(Rule::Coincident, {"l.end", "a.start", "origin"}),
                         rule(Rule::Tangent, {"a", "r"}), rule(Rule::Tangent, {"r", "b"}), rule(Rule::Tangent, {"b", "l"}), rule(Rule::Tangent, {"l", "a"}), rule(Rule::Horizontal, {"a"}), rule(Rule::Radius, {"r"}, 5),
                         rule(Rule::Distance, {"l.centre", "r.centre"}, 30)}};
        CHECK(solve(d).freedom == 1); // the other end can still be wider
        d.constraints.push_back(rule(Rule::Equal, {"l", "r"}));
        const Solution s = solve(d);
        CHECK(s.freedom == 0);
        near(find(s, "r").point(0), 30, 5);
        near(find(s, "b").point(1), 0, 10);
        const Area a = measure(find_profile(s.shapes));
        CHECK_THAT(a.area, WithinAbs(300 + 25 * pi, 1e-6));
        CHECK_THAT(a.moment_x / a.area, WithinAbs(15, 1e-6));
        CHECK_THAT(a.moment_y / a.area, WithinAbs(5, 1e-6));
    }
    SECTION("symmetry, midpoints, equal and parallel lines") {
        const Drawing d{{line("base", -9, 1, 12, 0), line("left", -9, 1, -5, 14), line("right", 12, 0, 4, 17), {"m", Kind::Point, {1, 1}}, circle("c", 5, 5, 2), circle("e", -4, 6, 3), line("top", -3, 30, 4, 31)},
                        {rule(Rule::Coincident, {"base.start", "left.start"}), rule(Rule::Coincident, {"base.end", "right.start"}), rule(Rule::Symmetric, {"base.start", "base.end", "y_axis"}), rule(Rule::Coincident, {"m", "x_axis"}),
                         rule(Rule::Midpoint, {"m", "base"}), rule(Rule::Equal, {"left", "right", "base"}), rule(Rule::Distance, {"base"}, 20), rule(Rule::Angle, {"base", "left"}, pi / 3), rule(Rule::Angle, {"base", "right"}, pi / 3),
                         rule(Rule::Symmetric, {"c", "e", "y_axis"}), rule(Rule::DistanceX, {"e.centre", "c.centre"}, 8), rule(Rule::DistanceY, {"origin", "c.centre"}, 5), rule(Rule::Radius, {"c"}, 1.5), rule(Rule::Parallel, {"base", "top"}),
                         rule(Rule::Symmetric, {"top.start", "top.end", "y_axis"}), rule(Rule::Distance, {"top", "base"}, 30), rule(Rule::Distance, {"top"}, 6)}};
        const Solution s = solve(d);
        CHECK(s.freedom == 0);
        near(find(s, "m").point(0), 0, 0);
        near(find(s, "left").point(1), 0, 10 * std::sqrt(3)); // an equilateral triangle
        near(find(s, "right").point(1), 0, 10 * std::sqrt(3));
        near(find(s, "e").point(0), -4, 5);
        CHECK_THAT(find(s, "e").at[2], WithinAbs(1.5, 1e-8));
        near(find(s, "top").point(1), 3, 30);
    }
}

TEST_CASE("Without constraints nothing moves", "[sketch]") {
    const Drawing d{{line("a", 0.1, 0.2, 1.0 / 3, 5), circle("c", 1, 2, 3)}, {}};
    const Solution s = solve(d);
    CHECK(s.freedom == 7);
    CHECK(s.loose == std::vector<std::string>{"a", "c"});
    near(find(s, "a").point(1), 1.0 / 3, 5);
    // Solving again from the stored position changes nothing at all.
    const Solution again = solve(d, s.memory);
    for (std::size_t i = 0; i < s.shapes.size(); ++i) CHECK(again.shapes[i].at == s.shapes[i].at);
}

TEST_CASE("Freedom and repeated constraints are named", "[sketch]") {
    Drawing d;
    add_rectangle(d, "r", {0, 0}, {40, 25}, false, false);
    CHECK(solve(d).freedom == 4);
    d.constraints.push_back(rule(Rule::Coincident, {"r_bottom.start", "origin"}));
    d.constraints.push_back(rule(Rule::Distance, {"r_bottom"}, 50));
    Solution s = solve(d);
    CHECK(s.freedom == 1);
    CHECK(s.loose == std::vector<std::string>{"r_right", "r_top", "r_left"});
    d.constraints.push_back(rule(Rule::Perpendicular, {"r_bottom", "r_right"}, 0, "extra")); // geometry already says so
    d.constraints.push_back(rule(Rule::Distance, {"r_top"}, 50, "again"));
    s = solve(d);
    CHECK(s.freedom == 1);
    CHECK(s.repeated == std::vector<std::string>{"extra", "again"});
    d.constraints.back().value = 60;
    const std::string text = message(d);
    CHECK_THAT(text, ContainsSubstring("contradict each other") && ContainsSubstring("again (60 mm)"));

    Drawing centred;
    add_rectangle(centred, "q", {-20, -10}, {40, 20}, true, false);
    centred.constraints.push_back(rule(Rule::Coincident, {"q_centre", "origin"}));
    centred.constraints.push_back(rule(Rule::Distance, {"q_left"}, 30));
    s = solve(centred);
    CHECK(s.freedom == 1);
    CHECK_THAT(find(s, "q_top").point(0).y, WithinAbs(15, 1e-8));
}

TEST_CASE("Impossible sketches say why", "[sketch]") {
    const std::vector<Shape> triangle{line("a", 0, 0, 30, 0), line("b", 30, 0, 10, 20), line("c", 10, 20, 0, 0)};
    const std::vector<Constraint> joined{rule(Rule::Coincident, {"a.end", "b.start"}), rule(Rule::Coincident, {"b.end", "c.start"}), rule(Rule::Coincident, {"c.end", "a.start", "origin"}), rule(Rule::Horizontal, {"a"}),
                                         rule(Rule::Distance, {"a"}, 30, "base"), rule(Rule::Distance, {"b"}, 28, "side")};
    Drawing d{triangle, joined};
    const Solution s = solve(d);
    d.constraints[4].value = 80; // longer than the other two together, but "c" has no length yet
    CHECK(message(d, s.memory) == "(solved)");
    d.constraints[4].value = 30;
    d.constraints.push_back(rule(Rule::Distance, {"c"}, 20, "third"));
    const Solution full = solve(d, s.memory);
    d.constraints[4].value = 60;
    const std::string text = message(d, full.memory);
    CHECK_THAT(text, ContainsSubstring("base (60 mm) does not fit") && ContainsSubstring("still works"));
    CHECK_THAT(text, ContainsSubstring("About 47.") || ContainsSubstring("About 48 mm")); // 28 + 20

    const auto with = [&](Constraint c) {
        Drawing e{triangle, joined};
        e.constraints.push_back(std::move(c));
        return message(e);
    };
    CHECK_THAT(with(rule(Rule::Horizontal, {"d"})), ContainsSubstring("nothing called \"d\""));
    CHECK_THAT(with(rule(Rule::Coincident, {"a.strat", "origin"})), ContainsSubstring("Did you mean \"a.start\"?"));
    CHECK_THAT(with(rule(Rule::Tangent, {"a", "b"})), ContainsSubstring("needs a line and a circle or arc"));
    CHECK_THAT(with(rule(Rule::Radius, {"a"}, 5)), ContainsSubstring("needs circles or arcs"));
    CHECK_THAT(with(rule(Rule::Distance, {"a.end", "b.start"}, 5)), ContainsSubstring("are joined"));
    CHECK_THAT(with(rule(Rule::Distance, {"a"}, -5)), ContainsSubstring("must be greater than"));
    CHECK_THAT(with(rule(Rule::Distance, {"a", "c"}, 5)), ContainsSubstring("not parallel") || ContainsSubstring("shrink") || ContainsSubstring("fit"));
    CHECK_THAT(message({{line("a", 1, 1, 1, 1)}, {}}), ContainsSubstring("starts and ends in the same place"));
    CHECK_THAT(message({{line("a", 1, 1, 2, 1), line("a", 1, 1, 1, 2)}, {}}), ContainsSubstring("used twice"));
    CHECK_THAT(message({{line("a", 1, 1, NAN, 1)}, {}}), ContainsSubstring("1,000,000"));
}

TEST_CASE("Points in the same place are joined once", "[sketch]") {
    Drawing d{{line("a", 0, 0, 10, 0), line("b", 10, 0, 10, 5), line("c", 10, 5, 0, 0), circle("h", 10, 5, 1)}, {rule(Rule::Coincident, {"a.end", "b.start"})}};
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    CHECK(missing_joins(d, {}) == Pairs{{"origin", "a.start"}, {"origin", "c.end"}, {"b.end", "c.start"}, {"b.end", "h.centre"}});
    CHECK(missing_joins(d, {}, 3) == Pairs{{"b.end", "h.centre"}});
}

TEST_CASE("Outlines are found with their holes", "[sketch]") {
    SECTION("islands inside holes") {
        Drawing d;
        add_rectangle(d, "plate", {0, 0}, {100, 60}, false, false);
        d.shapes.push_back(circle("hole", 50, 30, 20));
        d.shapes.push_back(circle("island", 50, 30, 10));
        d.shapes.push_back(circle("other", 200, 30, 5));
        d.shapes.push_back({"guide", Kind::Line, {-10, 30, 300, 30}, true}); // construction
        const Profile p = find_profile(d.shapes);
        REQUIRE(p.regions.size() == 3);
        CHECK(p.regions[0].holes.size() == 1);
        CHECK(p.regions[1].holes.empty());
        CHECK_THAT(measure(p).area, WithinAbs(6000 - 400 * pi + 100 * pi + 25 * pi, 1e-9));
        const auto [low, high] = reach(p, {0, 0}, {0, 1});
        CHECK_THAT(low, WithinAbs(-205, 1e-9)); // to the right of the y axis
        CHECK_THAT(high, WithinAbs(0, 1e-9));
    }
    SECTION("a hole whose corner lies between the ends of an arc") {
        // A slot with round ends of radius 10, and a hole 10 mm wide at the centre of one end. Turned in four directions. The middle of the
        // hole's first side lies exactly between the ends of the arc. Such a hole was once taken for a second body.
        for (const Point2 along : {Point2{1, 0}, Point2{0, 1}, Point2{-1, 0}, Point2{0, -1}})
            for (const auto &[top, bottom] : {std::pair{5.0, -5.0}, std::pair{0.0, -6.0}}) {
                const auto at = [&](double x, double y) { return Point2{x * along.x - y * along.y, x * along.y + y * along.x}; };
                const auto side = [&](const char *name, Point2 a, Point2 b) { return line(name, a.x, a.y, b.x, b.y); };
                const std::vector<Shape> s{side("low", at(0, -10), at(50, -10)), arc("right", at(50, 0), at(50, -10), at(50, 10)), side("high", at(50, 10), at(0, 10)), arc("left", at(0, 0), at(0, 10), at(0, -10)),
                                           side("a", at(55, top), at(45, top)), side("b", at(45, top), at(45, bottom)), side("c", at(45, bottom), at(55, bottom)), side("d", at(55, bottom), at(55, top))};
                const Profile p = find_profile(s);
                REQUIRE(p.regions.size() == 1);
                CHECK(p.regions[0].holes.size() == 1);
                CHECK_THAT(measure(p).area, WithinAbs(50 * 20 + 100 * pi - 10 * (top - bottom), 1e-9));
            }
    }
    SECTION("a half disc, drawn both ways") {
        for (const bool clockwise : {false, true}) {
            const std::vector<Shape> s{arc("bow", {0, 0}, clockwise ? Point2{-5, 0} : Point2{5, 0}, clockwise ? Point2{5, 0} : Point2{-5, 0}, clockwise), line("flat", -5, 0, 5, 0)};
            const Area a = measure(find_profile(s));
            CHECK_THAT(a.area, WithinAbs(12.5 * pi, 1e-12));
            CHECK_THAT(a.moment_y / a.area, WithinAbs(20 / (3 * pi), 1e-12)); // 4 r / (3 pi)
        }
    }
    const auto problem = [](std::vector<Shape> shapes) {
        try {
            find_profile(shapes);
        } catch (const Error &e) {
            return std::string(e.what());
        }
        return std::string("(fine)");
    };
    CHECK_THAT(problem({line("a", 0, 0, 10, 0), line("b", 10, 0, 5, 8), line("c", 5, 8.25, 0, 0)}),
               ContainsSubstring("open at b.end (5, 8)") && ContainsSubstring("c.start (5, 8.25), 0.25 mm away"));
    CHECK_THAT(problem({line("a", 0, 0, 10, 0), line("b", 10, 0, 5, 8), line("c", 5, 8, 0, 0), line("d", 5, 8, 20, 20)}), ContainsSubstring("branches at (5, 8), where b, c and d meet"));
    CHECK_THAT(problem({line("a", 0, 0, 10, 0), line("b", 10, 0, 0, 10), line("c", 0, 10, 10, 10), line("d", 10, 10, 0, 0)}), ContainsSubstring("crosses or touches itself at (5, 5), where b and d meet"));
    CHECK_THAT(problem({circle("a", 0, 0, 5), circle("b", 8, 0, 5)}), ContainsSubstring("where a and b meet"));
    CHECK_THAT(problem({circle("a", 0, 0, 5), circle("b", 10, 0, 5)}), ContainsSubstring("touches itself at (5, 0)"));
    CHECK_THAT(problem({circle("a", 0, 0, 5), circle("b", 0, 0, 5)}), ContainsSubstring("lie on top of each other"));
    CHECK_THAT(problem({line("a", 0, 0, 10, 0), line("b", 10, 0, 0, 0)}), ContainsSubstring("lie on top of each other"));
    CHECK_THAT(problem({{"g", Kind::Line, {0, 0, 1, 1}, true}}), ContainsSubstring("no outline yet"));
}

// Random outlines with rounded corners. The exact shape is made first. The sketch is then drawn wrong by a few millimetres and
// only gets the constraints, so the right answer is known.
TEST_CASE("Random sketches with arcs, tangents and symmetry find their exact shape", "[sketch-random]") {
    std::mt19937 random(7);
    const auto between = [&](double a, double b) { return a + (b - a) * (random() / 4294967295.0); };
    int wrong = 0, failed = 0, edits = 0, edit_failed = 0, edit_wrong = 0, total = 0;
    for (int round = 0; round < 400; ++round) {
        // Corners on a wavy circle; each is rounded by an arc that touches both neighbours.
        const std::size_t n = 3 + random() % 6;
        const double twist = between(0, 1);
        std::vector<double> radii;
        std::vector<Point2> corners;
        for (std::size_t i = 0; i < n; ++i) {
            const double a = twist + 2 * pi * (static_cast<double>(i) + between(-0.2, 0.2)) / static_cast<double>(n), r = between(60, 90);
            corners.push_back({r * std::cos(a), r * std::sin(a)}), radii.push_back(between(2, 6));
        }
        const auto exact = [&](const std::vector<double> &rounding) {
            std::vector<Shape> out;
            std::vector<Point2> in, leave, centre;
            for (std::size_t i = 0; i < n; ++i) {
                const Point2 c = corners[i], a = corners[(i + n - 1) % n], b = corners[(i + 1) % n];
                const Point2 u{a.x - c.x, a.y - c.y}, v{b.x - c.x, b.y - c.y};
                const double lu = std::hypot(u.x, u.y), lv = std::hypot(v.x, v.y), half = std::acos((u.x * v.x + u.y * v.y) / (lu * lv)) / 2, cut = rounding[i] / std::tan(half), far = rounding[i] / std::sin(half);
                const Point2 w{u.x / lu + v.x / lv, u.y / lu + v.y / lv};
                const double lw = std::hypot(w.x, w.y);
                in.push_back({c.x + u.x / lu * cut, c.y + u.y / lu * cut}), leave.push_back({c.x + v.x / lv * cut, c.y + v.y / lv * cut}), centre.push_back({c.x + w.x / lw * far, c.y + w.y / lw * far});
            }
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t k = (i + 1) % n;
                out.push_back(line("l" + std::to_string(i), leave[i].x, leave[i].y, in[k].x, in[k].y));
                out.push_back(arc("a" + std::to_string(k), centre[k], in[k], leave[k])); // a convex corner turns left
            }
            for (std::size_t i = 0; i < n; ++i) out.push_back({"p" + std::to_string(i), Kind::Point, {corners[i].x, corners[i].y}, true});
            // A hole in every second corner, and one mirrored on the first side.
            out.push_back(circle("hole", centre[0].x, centre[0].y, rounding[0] / 2));
            const Point2 o = corners[0], d{corners[1].x - o.x, corners[1].y - o.y}, h{centre[0].x - o.x, centre[0].y - o.y};
            const double s = 2 * (h.x * d.x + h.y * d.y) / (d.x * d.x + d.y * d.y);
            out.push_back(circle("mirrored", o.x + s * d.x - h.x, o.y + s * d.y - h.y, rounding[0] / 2));
            return out;
        };
        const auto distance = [&](std::size_t i, std::size_t k) { return std::hypot(corners[i].x - corners[k].x, corners[i].y - corners[k].y); };
        const std::vector<Shape> truth = exact(radii);
        Drawing d{truth, {}};
        for (Shape &s : d.shapes) {
            for (double &v : s.at) v += between(-0.8, 0.8);
            if (s.kind == Kind::Circle) s.at.back() = std::max(0.3, s.at.back());
            if (s.kind == Kind::Arc) s.at.back() = std::hypot(s.at[2] - s.at[0], s.at[3] - s.at[1]);
        }
        const auto id = [](const char *what, std::size_t i, const char *part = "") { return what + std::to_string(i) + part; };
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t k = (i + 1) % n;
            d.constraints.push_back(rule(Rule::Coincident, {id("l", i, ".end"), id("a", k, ".start")}));
            d.constraints.push_back(rule(Rule::Coincident, {id("a", k, ".end"), id("l", k, ".start")}));
            d.constraints.push_back(rule(Rule::Tangent, {id("l", i), id("a", k)}));
            d.constraints.push_back(rule(Rule::Tangent, {id("a", k), id("l", k)}));
            d.constraints.push_back(rule(Rule::Coincident, {id("p", i), id("l", i)}));
            d.constraints.push_back(rule(Rule::Coincident, {id("p", k), id("l", i)}));
            d.constraints.push_back(rule(i % 2 ? Rule::Radius : Rule::Diameter, {id("a", i)}, i % 2 ? radii[i] : 2 * radii[i], "r" + std::to_string(i)));
        }
        // The corners are placed by triangles from the first two.
        for (const auto &[i, axis] : {std::pair{0, Rule::DistanceX}, {0, Rule::DistanceY}}) d.constraints.push_back(rule(axis, {"origin", id("p", static_cast<std::size_t>(i))}, std::abs(axis == Rule::DistanceX ? corners[0].x : corners[0].y)));
        d.constraints.push_back(rule(Rule::Angle, {"l0"}, std::atan2(corners[1].y - corners[0].y, corners[1].x - corners[0].x)));
        d.constraints.push_back(rule(Rule::Distance, {"p0", "p1"}, distance(0, 1)));
        for (std::size_t i = 2; i < n; ++i) d.constraints.push_back(rule(Rule::Distance, {"p0", id("p", i)}, distance(0, i))), d.constraints.push_back(rule(Rule::Distance, {id("p", i - 1), id("p", i)}, distance(i - 1, i)));
        d.constraints.push_back(rule(Rule::Concentric, {"hole", "a0"}));
        d.constraints.push_back(rule(Rule::Diameter, {"hole"}, radii[0], "hole_size"));
        d.constraints.push_back(rule(Rule::Symmetric, {"hole", "mirrored", "l0"}));
        // Points drawn on the wrong side of an axis can't know which side was meant.
        if (std::abs(corners[0].x) < 2 || std::abs(corners[0].y) < 2) continue;
        const auto off = [](const std::vector<Shape> &a, const std::vector<Shape> &b) {
            double worst = 0;
            for (std::size_t i = 0; i < a.size(); ++i)
                for (std::size_t k = 0; k < a[i].at.size(); ++k) worst = std::max(worst, std::abs(a[i].at[k] - b[i].at[k]));
            return worst;
        };
        ++total;
        Solution s;
        try {
            s = solve(d);
        } catch (const Error &e) {
            UNSCOPED_INFO("round " << round << ": " << e.what());
            ++failed;
            continue;
        }
        if (off(s.shapes, truth) > 1e-7 || s.freedom != 0 || !s.repeated.empty()) {
            UNSCOPED_INFO("round " << round << ": off by " << off(s.shapes, truth) << ", freedom " << s.freedom << ", repeated " << s.repeated.size());
            ++wrong;
            continue;
        }
        CHECK(solve(d, s.memory).shapes[0].at == s.shapes[0].at);
        CHECK(solve(d).shapes[0].at == s.shapes[0].at); // the same again gives the same numbers

        // New radii, up to 80% larger or smaller. The corners stay, so the exact shape is known again.
        std::vector<double> next = radii;
        for (double &r : next) r *= between(0.3, 1.8);
        for (Constraint &c : d.constraints) {
            if (c.name[0] == 'r') c.value *= next[std::stoul(c.name.substr(1))] / radii[std::stoul(c.name.substr(1))];
            if (c.name == "hole_size") c.value = next[0];
        }
        ++edits;
        try {
            const Solution e = solve(d, s.memory);
            edit_wrong += off(e.shapes, exact(next)) > 1e-7;
        } catch (const Error &e) {
            UNSCOPED_INFO("round " << round << ", edit: " << e.what());
            ++edit_failed;
        }
    }
    CAPTURE(total, wrong, failed, edits, edit_wrong, edit_failed);
    CHECK(total > 300);
    CHECK(wrong == 0);
    CHECK(failed == 0);
    CHECK(edit_wrong == 0);
    CHECK(edit_failed == 0);
}
