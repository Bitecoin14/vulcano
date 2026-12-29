// SPDX-License-Identifier: LGPL-2.1-or-later
//
// How a sketch is solved. The equations are built by Task out of shapes and constraints, and solved by SplitSolver. The rest of
// this file makes sure that the answer is right and that a refusal can be understood: check_operands before solving, deviation and
// sound afterwards with formulas of our own, and explain if there is no solution.
#include "sketch.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "perf.hpp"
#include "split_solver.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <set>

namespace cad::sketch {
namespace {

constexpr double kTolerance = 1e-6; // mm; how far a finished sketch may be off
constexpr double kLargest = 1e6;    // mm
constexpr double kPi = std::numbers::pi;

double distance(Point2 a, Point2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
Point2 operator-(Point2 a, Point2 b) { return {a.x - b.x, a.y - b.y}; }
double cross(Point2 a, Point2 b) { return a.x * b.y - a.y * b.x; }
double dot(Point2 a, Point2 b) { return a.x * b.x + a.y * b.y; }
double length(Point2 a) { return std::hypot(a.x, a.y); }
double side(Point2 p, Point2 from, Point2 to) { return cross(to - from, p - from) / length(to - from); } // distance to a line, > 0 on its left

const char *text_of(Rule rule) {
    switch (rule) {
    case Rule::Coincident: return "coincident";
    case Rule::Horizontal: return "horizontal";
    case Rule::Vertical: return "vertical";
    case Rule::Parallel: return "parallel";
    case Rule::Perpendicular: return "perpendicular";
    case Rule::Tangent: return "tangent";
    case Rule::Equal: return "equal";
    case Rule::Concentric: return "concentric";
    case Rule::Symmetric: return "symmetric";
    case Rule::Midpoint: return "midpoint";
    case Rule::Fixed: return "fixed";
    case Rule::Distance: return "distance";
    case Rule::DistanceX: return "distance_x";
    case Rule::DistanceY: return "distance_y";
    case Rule::Angle: return "angle";
    case Rule::Radius: return "radius";
    case Rule::Diameter: return "diameter";
    }
    return "?";
}

std::string short_number(double v) {
    const double rounded = std::round(v * 1000) / 1000;
    return format(rounded == 0 ? 0 : rounded);
}

std::string describe(const Constraint &c) {
    if (!has_value(c.rule)) return c.name;
    return c.name + " (" + (c.rule == Rule::Angle ? short_number(c.value * 180 / kPi) + " deg" : short_number(c.value) + " mm") + ")";
}

std::size_t points_in(Kind kind) { return kind == Kind::Line ? 2 : kind == Kind::Arc ? 3 : 1; }
std::size_t values_in(Kind kind) { return 2 * points_in(kind) + (kind == Kind::Circle || kind == Kind::Arc); }
bool is_round(Kind kind) { return kind == Kind::Circle || kind == Kind::Arc; }

// "line1.end", or "line1" for the whole shape.
struct Ref {
    std::size_t shape = 0;
    int point = -1; // number of the point within the shape, or -1 for the whole shape
};

// The shapes of a drawing with the origin and the axes in front, and the points that are linked to each other.
class Points {
public:
    static constexpr std::size_t kBuiltIn = 3; // origin, x_axis, y_axis

    // Checks the shapes, moves them to where the last solve left them, and links the points that constraints put in the same place.
    Points(const Drawing &drawing, const Memory &memory) {
        shapes = {{"origin", Kind::Point, {0, 0}, true}, {"x_axis", Kind::Line, {0, 0, 1, 0}, true}, {"y_axis", Kind::Line, {0, 0, 0, 1}, true}};
        shapes.insert(shapes.end(), drawing.shapes.begin(), drawing.shapes.end());
        std::set<std::string> names;
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            Shape &s = shapes[i];
            if (!names.insert(s.name).second) throw Error("The name \"" + s.name + "\" is used twice in this sketch.");
            if (s.at.size() != values_in(s.kind)) throw Error(s.name + " has the wrong number of values.");
            for (const double v : s.at)
                if (!(std::abs(v) <= kLargest)) throw Error(s.name + " lies more than 1,000,000 mm from the origin.");
            if (s.kind == Kind::Line && distance(s.point(0), s.point(1)) < kTolerance) throw Error(s.name + " starts and ends in the same place, so it has no direction.");
            if (is_round(s.kind) && !(s.at.back() > kTolerance)) throw Error("The radius of " + s.name + " must be greater than 0.");
            if (s.kind == Kind::Arc && distance(s.point(1), s.point(2)) < kTolerance) throw Error(s.name + " starts and ends in the same place. Use a circle instead.");
            drawn.push_back(s.at);
            shift.emplace_back(s.at.size(), 0.0);
            remembered.push_back(false);
            if (const auto old = memory.find(s.name); old != memory.end() && old->second.now.size() == s.at.size() && old->second.drawn.size() == s.at.size()) {
                const auto usable = [](double v) { return std::abs(v) <= kLargest; };
                if (std::all_of(old->second.now.begin(), old->second.now.end(), usable) && std::all_of(old->second.drawn.begin(), old->second.drawn.end(), usable)) {
                    remembered.back() = true;
                    for (std::size_t k = 0; k < s.at.size(); ++k) shift.back()[k] = drawn.back()[k] - old->second.drawn[k];
                    s.at = old->second.now;
                }
            }
            first_point.push_back(parent.size());
            for (std::size_t k = 0; k < points_in(s.kind); ++k) parent.push_back(parent.size());
        }
        link(first_point[0], first_point[1]), link(first_point[0], first_point[2]); // both axes start at the origin
        for (const Constraint &c : drawing.constraints) {
            if (c.rule != Rule::Coincident && c.rule != Rule::Concentric) continue;
            const std::vector<Ref> refs = find_all(c);
            std::optional<std::size_t> first;
            for (const Ref &r : refs) {
                const Kind kind = shapes[r.shape].kind;
                if (c.rule == Rule::Coincident ? !is_point(r) : !is_point(r) && !is_round(kind)) continue;
                const std::size_t p = number(r.point < 0 ? Ref{r.shape, 0} : r);
                if (first) link(*first, p);
                else first = p;
            }
        }
    }

    bool is_point(const Ref &r) const { return r.point >= 0 || shapes[r.shape].kind == Kind::Point; }
    bool is_line(const Ref &r) const { return r.point < 0 && shapes[r.shape].kind == Kind::Line; }
    bool is_circle(const Ref &r) const { return r.point < 0 && is_round(shapes[r.shape].kind); }
    std::size_t number(const Ref &r) const { return first_point[r.shape] + static_cast<std::size_t>(std::max(r.point, 0)); }
    Point2 place(const Ref &r) const { return shapes[r.shape].point(static_cast<std::size_t>(std::max(r.point, 0))); }
    std::size_t root(std::size_t p) const {
        while (parent[p] != p) p = parent[p];
        return p;
    }
    bool linked(const Ref &a, const Ref &b) const { return root(number(a)) == root(number(b)); }
    void link(std::size_t a, std::size_t b) {
        a = root(a), b = root(b);
        parent[std::max(a, b)] = std::min(a, b); // the first one stands for all, so the origin always does
    }

    Ref find(const std::string &text) const {
        const std::size_t dot = text.find('.');
        const std::string name = text.substr(0, dot), part = dot == std::string::npos ? "" : text.substr(dot + 1);
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            if (shapes[i].name != name) continue;
            if (dot == std::string::npos) return {i, -1};
            const auto parts = parts_of(i);
            if (const auto it = std::find(parts.begin(), parts.end(), part); it != parts.end()) return {i, static_cast<int>(it - parts.begin())};
        }
        std::vector<std::string> choices;
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            choices.push_back(shapes[i].name);
            for (const std::string &p : parts_of(i)) choices.push_back(shapes[i].name + "." + p);
        }
        throw Error("There is nothing called \"" + text + "\" in this sketch." + did_you_mean(text, choices));
    }
    std::vector<Ref> find_all(const Constraint &c) const {
        std::vector<Ref> out;
        for (const std::string &text : c.of) try {
                out.push_back(find(text));
            } catch (const Error &error) {
                throw Error(c.name + ": " + error.what());
            }
        return out;
    }
    std::vector<std::string> parts_of(std::size_t shape) const {
        if (shape < kBuiltIn) return {};
        switch (shapes[shape].kind) {
        case Kind::Line: return {"start", "end"};
        case Kind::Circle: return {"centre"};
        case Kind::Arc: return {"centre", "start", "end"};
        case Kind::Point: break;
        }
        return {};
    }

    std::vector<Shape> shapes;                 // where the solve starts
    std::vector<std::vector<double>> drawn;    // where they are drawn now
    std::vector<std::vector<double>> shift;    // how far the drawn position moved since the last solve
    std::vector<char> remembered;              // has a position from the last solve
    std::vector<std::size_t> first_point, parent;
};

// The point where two lines share an end, as numbers of their ends.
std::optional<std::pair<int, int>> shared_end(const Points &points, const Ref &a, const Ref &b) {
    for (const int i : {0, 1})
        for (const int k : {0, 1})
            if (points.linked({a.shape, i}, {b.shape, k})) return std::pair{i, k};
    return std::nullopt;
}

// The directions between which an angle is measured: away from the corner if the lines share one, otherwise from start to end.
std::pair<Point2, Point2> arms(const Points &points, const std::vector<Shape> &shapes, const Ref &a, const Ref &b) {
    const auto corner = shared_end(points, a, b);
    const auto direction = [&](const Ref &r, bool flip) { return flip ? shapes[r.shape].point(0) - shapes[r.shape].point(1) : shapes[r.shape].point(1) - shapes[r.shape].point(0); };
    return {direction(a, corner && corner->first == 1), direction(b, corner && corner->second == 1)};
}

[[noreturn]] void needs(const Constraint &c, const std::string &what) { throw Error(c.name + ": \"" + text_of(c.rule) + "\" needs " + what + "."); }

// Checks that a constraint is applied to the right kind of shapes, and its value.
void check_operands(const Points &points, const Constraint &c, const std::vector<Ref> &refs) {
    const auto all = [&](auto &&test) { return std::all_of(refs.begin(), refs.end(), test); };
    const auto line = [&](const Ref &r) { return points.is_line(r); };
    const auto round = [&](const Ref &r) { return points.is_circle(r); };
    const auto point = [&](const Ref &r) { return points.is_point(r); };
    const std::size_t n = refs.size();
    switch (c.rule) {
    case Rule::Coincident:
        if (n < 2 || std::count_if(refs.begin(), refs.end(), point) < static_cast<std::ptrdiff_t>(n) - 1) needs(c, "two or more points, or points and one line, circle or arc");
        break;
    case Rule::Horizontal:
    case Rule::Vertical:
        if (n == 0 || !(all(line) || (n == 2 && all(point)))) needs(c, "lines, or two points");
        break;
    case Rule::Parallel:
        if (n < 2 || !all(line)) needs(c, "two or more lines");
        break;
    case Rule::Perpendicular:
        if (n != 2 || !all(line)) needs(c, "two lines");
        break;
    case Rule::Tangent:
        if (n != 2 || !std::any_of(refs.begin(), refs.end(), round) || !all([&](const Ref &r) { return line(r) || round(r); })) needs(c, "a line and a circle or arc, or two circles or arcs");
        break;
    case Rule::Equal:
        if (n < 2 || !(all(line) || all(round))) needs(c, "two or more lines, or two or more circles or arcs");
        break;
    case Rule::Concentric:
        if (n < 2 || !all([&](const Ref &r) { return round(r) || point(r); })) needs(c, "two or more circles, arcs or points");
        break;
    case Rule::Symmetric:
        if (n != 3 || !((point(refs[0]) && point(refs[1])) || (round(refs[0]) && round(refs[1]))) || round(refs[2])) needs(c, "two points or two circles, and then the line or point in the middle");
        break;
    case Rule::Midpoint:
        if (n != 2 || !point(refs[0]) || !line(refs[1])) needs(c, "a point and then a line");
        break;
    case Rule::Fixed:
        if (n == 0) needs(c, "at least one shape or point");
        break;
    case Rule::Distance:
        if (!((n == 1 && line(refs[0])) || (n == 2 && all([&](const Ref &r) { return line(r) || point(r); })))) needs(c, "a line, or two points or lines. For circles, use their centre, such as \"circle1.centre\"");
        break;
    case Rule::DistanceX:
    case Rule::DistanceY:
        if (!((n == 1 && line(refs[0])) || (n == 2 && all(point)))) needs(c, "a line or two points");
        break;
    case Rule::Angle:
        if (n == 0 || n > 2 || !all(line)) needs(c, "one line, for the angle to the x axis, or two lines");
        break;
    case Rule::Radius:
    case Rule::Diameter:
        if (n == 0 || !all(round)) needs(c, "circles or arcs");
        break;
    }
    if (!has_value(c.rule)) return;
    if (c.rule == Rule::Angle) {
        if (!(std::abs(c.value) <= 2 * kPi) || (n == 2 && !(c.value >= 0 && c.value <= kPi * (1 + 1e-12)))) throw Error(c.name + ": the angle between two lines must be from 0 to 180 deg, and an angle to the x axis from -360 to 360 deg.");
    } else if (c.rule == Rule::DistanceX || c.rule == Rule::DistanceY) {
        if (!(c.value >= 0 && c.value <= kLargest)) throw Error(c.name + " must be from 0 to 1,000,000 mm, but is " + format(c.value) + " mm. Which side it is on follows from the drawing.");
    } else if (!(c.value > 1e-4 && c.value <= kLargest)) throw Error(c.name + " must be greater than 0.0001 mm and at most 1,000,000 mm, but is " + format(c.value) + " mm.");
}

// How far a constraint is from being met, in mm (angles: at the end of the longer line). Uses only the final positions.
double deviation(const Points &points, const std::vector<Shape> &shapes, const Constraint &c, const std::vector<Ref> &refs) {
    const auto at = [&](const Ref &r) { return shapes[r.shape].point(static_cast<std::size_t>(std::max(r.point, 0))); };
    const auto from = [&](const Ref &r) { return shapes[r.shape].point(0); };
    const auto to = [&](const Ref &r) { return shapes[r.shape].point(1); };
    const auto along = [&](const Ref &r) { return to(r) - from(r); };
    const auto radius = [&](const Ref &r) { return shapes[r.shape].at.back(); };
    const auto off_line = [&](Point2 p, const Ref &l) { return std::abs(side(p, from(l), to(l))); };
    double worst = 0;
    const auto note = [&](double v) { worst = std::isfinite(v) ? std::max(worst, std::abs(v)) : 1e9; };
    switch (c.rule) {
    case Rule::Coincident: {
        const auto curve = std::find_if(refs.begin(), refs.end(), [&](const Ref &r) { return !points.is_point(r); });
        const auto first = std::find_if(refs.begin(), refs.end(), [&](const Ref &r) { return points.is_point(r); });
        for (const Ref &r : refs) {
            if (!points.is_point(r)) continue;
            note(distance(at(r), at(*first)));
            if (curve != refs.end()) note(points.is_line(*curve) ? off_line(at(r), *curve) : distance(at(r), from(*curve)) - radius(*curve));
        }
        break;
    }
    case Rule::Horizontal:
    case Rule::Vertical: {
        const auto level = [&](Point2 a, Point2 b) { note(c.rule == Rule::Horizontal ? a.y - b.y : a.x - b.x); };
        if (points.is_point(refs[0])) level(at(refs[0]), at(refs[1]));
        else
            for (const Ref &r : refs) level(from(r), to(r));
        break;
    }
    case Rule::Parallel:
        for (const Ref &r : refs) note(cross(along(refs[0]), along(r)) / std::min(length(along(refs[0])), length(along(r))));
        break;
    case Rule::Perpendicular: note(dot(along(refs[0]), along(refs[1])) / std::min(length(along(refs[0])), length(along(refs[1])))); break;
    case Rule::Tangent: {
        const Ref &a = points.is_line(refs[0]) ? refs[0] : refs[1], &b = points.is_line(refs[0]) ? refs[1] : refs[0];
        if (points.is_line(a)) note(off_line(from(b), a) - radius(b));
        else {
            const double d = distance(from(a), from(b));
            note(std::min(std::abs(d - radius(a) - radius(b)), std::abs(d - std::abs(radius(a) - radius(b)))));
        }
        break;
    }
    case Rule::Equal:
        for (const Ref &r : refs) note(points.is_line(r) ? length(along(r)) - length(along(refs[0])) : radius(r) - radius(refs[0]));
        break;
    case Rule::Concentric:
        for (const Ref &r : refs) note(distance(at(r), at(refs[0])));
        break;
    case Rule::Symmetric: {
        const Point2 a = at(refs[0]), b = at(refs[1]);
        if (points.is_circle(refs[0])) note(radius(refs[0]) - radius(refs[1]));
        if (points.is_line(refs[2])) {
            const Point2 o = from(refs[2]), d = along(refs[2]), v = a - o;
            const double share = 2 * dot(v, d) / dot(d, d);
            note(distance({o.x + share * d.x - v.x, o.y + share * d.y - v.y}, b));
        } else note(distance({2 * at(refs[2]).x - a.x, 2 * at(refs[2]).y - a.y}, b));
        break;
    }
    case Rule::Midpoint: note(distance(at(refs[0]), {(from(refs[1]).x + to(refs[1]).x) / 2, (from(refs[1]).y + to(refs[1]).y) / 2})); break;
    case Rule::Fixed:
        for (const Ref &r : refs) {
            const std::vector<double> &wanted = points.drawn[r.shape], &now = shapes[r.shape].at;
            const Point2 centre{wanted[0], wanted[1]};
            for (std::size_t p = 0; p < points_in(shapes[r.shape].kind); ++p) {
                if (r.point >= 0 && static_cast<std::size_t>(r.point) != p) continue;
                const Point2 a{wanted[2 * p], wanted[2 * p + 1]}, b = shapes[r.shape].point(p);
                if (shapes[r.shape].kind == Kind::Arc && r.point < 0 && p == 2) note(cross(a - centre, b - centre) / length(a - centre)); // only its direction counts
                else note(distance(a, b));
            }
            if (points.is_circle(r) && shapes[r.shape].kind == Kind::Circle) note(now.back() - wanted.back());
        }
        break;
    case Rule::Distance:
        if (refs.size() == 1) note(length(along(refs[0])) - c.value);
        else if (points.is_point(refs[0]) && points.is_point(refs[1])) note(distance(at(refs[0]), at(refs[1])) - c.value);
        else {
            const Ref &l = points.is_line(refs[0]) ? refs[0] : refs[1], &other = points.is_line(refs[0]) ? refs[1] : refs[0];
            if (points.is_point(other)) note(off_line(at(other), l) - c.value);
            else note(off_line(from(other), l) - c.value), note(off_line(to(other), l) - c.value);
        }
        break;
    case Rule::DistanceX:
    case Rule::DistanceY: {
        const Point2 d = refs.size() == 1 ? along(refs[0]) : at(refs[1]) - at(refs[0]);
        note(std::abs(c.rule == Rule::DistanceX ? d.x : d.y) - c.value);
        break;
    }
    case Rule::Angle: {
        const auto [a, b] = refs.size() == 1 ? std::pair{Point2{1, 0}, along(refs[0])} : arms(points, shapes, refs[0], refs[1]);
        const double angle = std::atan2(cross(a, b), dot(a, b)), miss = std::remainder((refs.size() == 1 ? angle : std::abs(angle)) - c.value, 2 * kPi);
        note(miss * std::min(length(b), refs.size() == 1 ? length(b) : length(a)));
        break;
    }
    case Rule::Radius:
        for (const Ref &r : refs) note(radius(r) - c.value);
        break;
    case Rule::Diameter:
        for (const Ref &r : refs) note(2 * radius(r) - c.value);
        break;
    }
    return worst;
}

// Two circles that touch, from outside or one inside the other. PlaneGCS's own version works with squares, which makes its error
// depend on the size.
class CirclesTouch final : public GCS::Constraint {
public:
    CirclesTouch(const GCS::Circle &a, const GCS::Circle &b, double sign_a, double sign_b) : sign_a_(sign_a), sign_b_(sign_b) {
        pvec = {a.center.x, a.center.y, b.center.x, b.center.y, a.rad, b.rad};
        origpvec = pvec;
        rescale();
    }
    double error() override { return scale * (std::hypot(*pvec[2] - *pvec[0], *pvec[3] - *pvec[1]) - sign_a_ * *pvec[4] - sign_b_ * *pvec[5]); }
    double grad(double *p) override {
        const double dx = *pvec[2] - *pvec[0], dy = *pvec[3] - *pvec[1], d = std::max(std::hypot(dx, dy), 1e-12);
        const double slopes[6] = {-dx / d, -dy / d, dx / d, dy / d, -sign_a_, -sign_b_};
        double sum = 0;
        for (std::size_t i = 0; i < 6; ++i)
            if (pvec[i] == p) sum += slopes[i];
        return scale * sum;
    }

private:
    double sign_a_, sign_b_;
};

// Turns a drawing into equations and solves them.
class Task {
public:
    Task(const Drawing &drawing, const Memory &memory) : drawing_(drawing), points_(drawing, memory) {
        for (const Constraint &c : drawing.constraints) {
            refs_.push_back(points_.find_all(c));
            check_operands(points_, c, refs_.back());
        }
        place_points();
        for (std::size_t i = Points::kBuiltIn; i < points_.shapes.size(); ++i) // the ends of an arc lie on its circle
            if (points_.shapes[i].kind == Kind::Arc)
                for (const int end : {1, 2}) on_circle(at({i, end}), circle({i, -1}), 0);
        for (std::size_t i = 0; i < drawing.constraints.size(); ++i) add(drawing.constraints[i], refs_[i], static_cast<int>(i) + 1);
        for (const auto &[value, target] : targets_) start_values_.push_back(*value);
    }

    Solution run() {
        const std::vector<double> start = values();
        // First only bring the shapes into line, with the sizes they were drawn with. Then change the sizes step by step.
        SplitSolver::Result result = solver_.solve();
        const bool in_line = result.solved;
        if (in_line) {
            solver_.drop_repeated();
            result = solver_.change(targets_, small_change() ? 1 : 10, shifts_);
        }
        if (!result.solved || !sound()) {
            set(start);
            for (const auto &[value, by] : shifts_) *value += by;
            for (const auto &[value, target] : targets_) *value = target;
            solver_.start_over();
            result = solver_.solve();
            if (!result.solved || !sound()) explain(result, in_line, start);
        }
        snap();
        return finish();
    }

    // Dragging. Comes after run().
    bool grab(const std::string &point) {
        const Ref r = points_.find(point);
        if (!points_.is_point(r)) throw Error(quoted(point) + " is not a point. Drag one of its ends, such as " + quoted(point + "." + (points_.is_circle(r) ? "centre" : "start")) + ".");
        grip_ = at(r);
        return solver_.start_drag(grip_);
    }
    void drag_to(Point2 target) {
        const std::vector<double> before = values();
        solver_.drag_to(target.x, target.y);
        if (!sound()) set(before); // such as a line that would shrink to a point
    }
    Point2 grip() const { return now(grip_); }
    std::vector<Shape> shapes() const {
        const std::vector<Shape> all = current();
        return {all.begin() + Points::kBuiltIn, all.end()};
    }
    Solution let_go() {
        solver_.end_drag();
        snap();
        return finish();
    }

private:
    using Pointer = double *;

    GCS::Point at(const Ref &r) const { return places_[points_.root(points_.number(r))]; }
    GCS::Line line(const Ref &r) const {
        GCS::Line l;
        l.p1 = at({r.shape, 0}), l.p2 = at({r.shape, 1});
        return l;
    }
    GCS::Circle circle(const Ref &r) const {
        GCS::Circle c;
        c.center = at({r.shape, 0}), c.rad = radii_[r.shape];
        return c;
    }
    // Current positions, also after points were brought together.
    static Point2 now(const GCS::Point &p) { return {*p.x, *p.y}; }

    void place_points() {
        // Linked points become one. It starts in their middle, or where they were after the last solve.
        std::vector<std::vector<Ref>> members(points_.parent.size());
        for (std::size_t i = 0; i < points_.shapes.size(); ++i)
            for (std::size_t p = 0; p < points_in(points_.shapes[i].kind); ++p) {
                const Ref r{i, static_cast<int>(p)};
                members[points_.root(points_.number(r))].push_back(r);
            }
        places_.resize(members.size());
        radii_.resize(points_.shapes.size(), nullptr);
        const auto middle = [](const std::vector<Point2> &list) { // exactly the point itself if all are the same
            Point2 sum;
            for (const Point2 &p : list) sum.x += p.x - list[0].x, sum.y += p.y - list[0].y;
            const double n = static_cast<double>(list.size());
            return Point2{list[0].x + sum.x / n, list[0].y + sum.y / n};
        };
        for (std::size_t root = 0; root < members.size(); ++root) {
            if (members[root].empty()) continue;
            const Point2 first = points_.place(members[root][0]);
            if (root < 5) { // the origin and the ends of the axes
                places_[root] = solver_.fixed_point(first.x, first.y);
                continue;
            }
            std::vector<Point2> old, all, shift;
            for (const Ref &r : members[root]) {
                const auto k = static_cast<std::size_t>(r.point);
                all.push_back(points_.place(r));
                if (!points_.remembered[r.shape]) continue;
                old.push_back(all.back());
                shift.push_back({points_.shift[r.shape][2 * k], points_.shift[r.shape][2 * k + 1]});
            }
            const Point2 start = middle(old.empty() ? all : old);
            places_[root] = solver_.point(start.x, start.y);
            unknowns_.push_back(places_[root].x), unknowns_.push_back(places_[root].y);
            if (shift.empty()) continue;
            const Point2 by = middle(shift);
            if (by.x != 0) shifts_.emplace_back(places_[root].x, by.x);
            if (by.y != 0) shifts_.emplace_back(places_[root].y, by.y);
        }
        for (std::size_t i = 0; i < points_.shapes.size(); ++i) {
            if (!is_round(points_.shapes[i].kind)) continue;
            radii_[i] = solver_.unknown(points_.shapes[i].at.back());
            unknowns_.push_back(radii_[i]);
            if (points_.shift[i].back() != 0) shifts_.emplace_back(radii_[i], points_.shift[i].back());
        }
    }

    // A size that starts at the value it was drawn with and has to become the target.
    double *size(double drawn, double target, int tag) {
        double *p = solver_.fixed(std::abs(drawn - target) < 1e-7 ? target : drawn);
        if (*p != target) targets_.emplace_back(p, target), target_tags_.push_back(tag);
        return p;
    }

    void equal(double *a, double *b, int tag) {
        solver_.add([=] { return new GCS::ConstraintEqual(a, b); }, tag);
    }
    void on_circle(GCS::Point p, GCS::Circle c, int tag) {
        solver_.add([=]() mutable { return new GCS::ConstraintP2PDistance(p, c.center, c.rad); }, tag);
    }
    void on_line(GCS::Point p, GCS::Line l, int tag) {
        solver_.add([=]() mutable { return new GCS::ConstraintPointOnLine(p, l); }, tag);
    }
    void halfway(double *middle, double *a, double *b, int tag) {
        solver_.add([=] { return new GCS::ConstraintCenterOfGravity({middle, a, b}, {0.5, 0.5}); }, tag);
    }
    void right_angle(GCS::Point a, GCS::Point b, GCS::Point c, GCS::Point d, int tag) {
        solver_.add([=]() mutable { return new GCS::ConstraintPerpendicular(a, b, c, d); }, tag);
    }

    // Turns one constraint into equations for PlaneGCS. A size starts with the value it has in the drawing (see "size") and is
    // changed later, when the shapes are in line.
    void add(const Constraint &c, const std::vector<Ref> &refs, int tag) {
        switch (c.rule) {
        case Rule::Coincident: { // points that lie on each other are already one
            const auto curve = std::find_if(refs.begin(), refs.end(), [&](const Ref &r) { return !points_.is_point(r); });
            if (curve == refs.end()) break;
            const Ref &p = curve == refs.begin() ? refs[1] : refs[0];
            if (points_.is_line(*curve)) on_line(at(p), line(*curve), tag);
            else on_circle(at(p), circle(*curve), tag);
            break;
        }
        case Rule::Concentric: break;
        case Rule::Horizontal:
        case Rule::Vertical: {
            const auto level = [&](GCS::Point a, GCS::Point b) { c.rule == Rule::Horizontal ? equal(a.y, b.y, tag) : equal(a.x, b.x, tag); };
            if (points_.is_point(refs[0])) level(at(refs[0]), at(refs[1]));
            else
                for (const Ref &r : refs) level(line(r).p1, line(r).p2);
            break;
        }
        case Rule::Parallel:
            for (std::size_t i = 1; i < refs.size(); ++i) solver_.add([a = line(refs[0]), b = line(refs[i])]() mutable { return new GCS::ConstraintParallel(a, b); }, tag);
            break;
        case Rule::Perpendicular: right_angle(line(refs[0]).p1, line(refs[0]).p2, line(refs[1]).p1, line(refs[1]).p2, tag); break;
        case Rule::Tangent: tangent(refs[0], refs[1], tag); break;
        case Rule::Equal:
            for (std::size_t i = 1; i < refs.size(); ++i)
                if (points_.is_line(refs[0])) solver_.add([a = line(refs[0]), b = line(refs[i])]() mutable { return new GCS::ConstraintEqualLineLength(a, b); }, tag);
                else equal(circle(refs[0]).rad, circle(refs[i]).rad, tag);
            break;
        case Rule::Symmetric: {
            GCS::Point a = at({refs[0].shape, std::max(refs[0].point, 0)}), b = at({refs[1].shape, std::max(refs[1].point, 0)});
            if (points_.is_circle(refs[0])) equal(circle(refs[0]).rad, circle(refs[1]).rad, tag);
            if (points_.is_line(refs[2])) {
                GCS::Line l = line(refs[2]);
                if (distance(now(a), now(b)) < kTolerance) throw Error(c.name + ": " + c.of[0] + " and " + c.of[1] + " are drawn in the same place, so it isn't clear how to mirror them. Draw them on different sides.");
                right_angle(a, b, l.p1, l.p2, tag);
                solver_.add([=]() mutable { return new GCS::ConstraintMidpointOnLine(a, b, l.p1, l.p2); }, tag);
            } else halfway(at(refs[2]).x, a.x, b.x, tag), halfway(at(refs[2]).y, a.y, b.y, tag);
            break;
        }
        case Rule::Midpoint: {
            const GCS::Line l = line(refs[1]);
            halfway(at(refs[0]).x, l.p1.x, l.p2.x, tag), halfway(at(refs[0]).y, l.p1.y, l.p2.y, tag);
            break;
        }
        case Rule::Fixed:
            for (const Ref &r : refs) fix(r, tag);
            break;
        case Rule::Distance: {
            if (refs.size() == 1 || (points_.is_point(refs[0]) && points_.is_point(refs[1]))) {
                GCS::Point a = refs.size() == 1 ? line(refs[0]).p1 : at(refs[0]), b = refs.size() == 1 ? line(refs[0]).p2 : at(refs[1]);
                if (a.x == b.x) throw Error(c.name + ": " + c.of[0] + " and " + c.of.back() + " are joined, so there is no distance between them.");
                double *d = size(distance(now(a), now(b)), c.value, tag);
                solver_.add([=]() mutable { return new GCS::ConstraintP2PDistance(a, b, d); }, tag);
                break;
            }
            const Ref &l = points_.is_line(refs[0]) ? refs[0] : refs[1], &other = points_.is_line(refs[0]) ? refs[1] : refs[0];
            to_line(at({other.shape, std::max(other.point, 0)}), line(l), c.value, tag);
            break;
        }
        case Rule::DistanceX:
        case Rule::DistanceY: {
            const GCS::Point a = refs.size() == 1 ? line(refs[0]).p1 : at(refs[0]), b = refs.size() == 1 ? line(refs[0]).p2 : at(refs[1]);
            double *from = c.rule == Rule::DistanceX ? a.x : a.y, *to = c.rule == Rule::DistanceX ? b.x : b.y;
            if (from == to && c.value > 0) throw Error(c.name + ": " + c.of[0] + " and " + c.of.back() + " are joined, so there is no distance between them.");
            if (*to < *from) std::swap(from, to);
            double *d = size(*to - *from, c.value, tag);
            solver_.add([=] { return new GCS::ConstraintDifference(from, to, d); }, tag);
            break;
        }
        case Rule::Angle: angle(refs, c.value, tag); break;
        case Rule::Radius:
        case Rule::Diameter:
            for (const Ref &r : refs) equal(circle(r).rad, size(*circle(r).rad, c.rule == Rule::Radius ? c.value : c.value / 2, tag), tag);
            break;
        }
    }

    void to_line(GCS::Point p, GCS::Line l, double value, int tag) {
        const double drawn = side(now(p), now(l.p1), now(l.p2));
        double *d = size(std::abs(drawn), value, tag);
        solver_.add([=]() mutable { return new GCS::ConstraintP2LDistance(p, l, d, drawn >= 0); }, tag);
    }

    void angle(const std::vector<Ref> &refs, double value, int tag) {
        if (refs.size() == 1) {
            GCS::Line l = line(refs[0]);
            const Point2 d = now(l.p2) - now(l.p1);
            const double drawn = std::atan2(d.y, d.x);
            double *a = size(drawn, drawn + std::remainder(value - drawn, 2 * kPi), tag); // the short way round
            solver_.add([=]() mutable { return new GCS::ConstraintP2PAngle(l.p1, l.p2, a); }, tag);
            return;
        }
        GCS::Line a = line(refs[0]), b = line(refs[1]);
        if (const auto corner = shared_end(points_, refs[0], refs[1])) {
            if (corner->first == 1) std::swap(a.p1, a.p2);
            if (corner->second == 1) std::swap(b.p1, b.p2);
        }
        const Point2 u = now(a.p2) - now(a.p1), v = now(b.p2) - now(b.p1);
        const double drawn = std::atan2(cross(u, v), dot(u, v));
        double *d = size(drawn, drawn < 0 ? -value : value, tag);
        solver_.add([=]() mutable { return new GCS::ConstraintL2LAngle(a.p1, a.p2, b.p1, b.p2, d); }, tag);
    }

    void fix(const Ref &r, int tag) {
        const std::vector<double> &wanted = points_.drawn[r.shape];
        const Kind kind = points_.shapes[r.shape].kind;
        for (std::size_t p = 0; p < points_in(kind); ++p) {
            if (r.point >= 0 && static_cast<std::size_t>(r.point) != p) continue;
            GCS::Point here = at({r.shape, static_cast<int>(p)});
            if (kind == Kind::Arc && r.point < 0 && p == 2) { // the radius follows from the start, so only the direction is left
                GCS::Point centre = at({r.shape, 0});
                const double target = std::atan2(wanted[5] - wanted[1], wanted[4] - wanted[0]), drawn = std::atan2(*here.y - *centre.y, *here.x - *centre.x);
                double *a = size(target + std::remainder(drawn - target, 2 * kPi), target, tag);
                solver_.add([=]() mutable { return new GCS::ConstraintP2PAngle(centre, here, a); }, tag);
                continue;
            }
            equal(here.x, size(*here.x, wanted[2 * p], tag), tag);
            equal(here.y, size(*here.y, wanted[2 * p + 1], tag), tag);
        }
        if (kind == Kind::Circle && r.point < 0) equal(radii_[r.shape], size(*radii_[r.shape], wanted.back(), tag), tag);
    }

    // Points that lie on a shape whatever happens.
    std::vector<std::size_t> points_on(const Ref &r) const {
        std::vector<std::size_t> out;
        const auto add = [&](const Ref &p) { out.push_back(points_.root(points_.number(p))); };
        if (points_.shapes[r.shape].kind == Kind::Line) add({r.shape, 0}), add({r.shape, 1});
        if (points_.shapes[r.shape].kind == Kind::Arc) add({r.shape, 1}), add({r.shape, 2});
        for (std::size_t i = 0; i < refs_.size(); ++i) {
            const auto &refs = refs_[i];
            if (drawing_.constraints[i].rule != Rule::Coincident || std::none_of(refs.begin(), refs.end(), [&](const Ref &s) { return s.point < 0 && s.shape == r.shape; })) continue;
            for (const Ref &p : refs)
                if (points_.is_point(p)) add(p);
        }
        return out;
    }

    void tangent(const Ref &first, const Ref &second, int tag) {
        const Ref &a = points_.is_line(first) ? first : second, &b = points_.is_line(first) ? second : first; // the line comes first, if there is one
        // If both pass through the same point, they touch there. Comparing directions at that point is much better behaved
        // than comparing the distance with the radius, which has a double solution there.
        const std::vector<std::size_t> on_a = points_on(a), on_b = points_on(b);
        const auto shared = std::find_if(on_a.begin(), on_a.end(), [&](std::size_t p) { return std::find(on_b.begin(), on_b.end(), p) != on_b.end(); });
        if (points_.is_line(a)) {
            GCS::Line l = line(a);
            if (shared != on_a.end()) right_angle(circle(b).center, places_[*shared], l.p1, l.p2, tag);
            else {
                GCS::Circle c = circle(b);
                const bool left = side(now(c.center), now(l.p1), now(l.p2)) >= 0;
                solver_.add([=]() mutable { return new GCS::ConstraintP2LDistance(c.center, l, c.rad, left); }, tag);
            }
            return;
        }
        const GCS::Circle c = circle(a), d = circle(b);
        if (shared != on_a.end()) {
            GCS::Line u, v;
            u.p1 = c.center, u.p2 = places_[*shared], v.p1 = d.center, v.p2 = places_[*shared];
            solver_.add([=]() mutable { return new GCS::ConstraintParallel(u, v); }, tag);
            return;
        }
        const double apart = distance(now(c.center), now(d.center)), sum = *c.rad + *d.rad, difference = *c.rad - *d.rad;
        const bool inside = std::abs(apart - std::abs(difference)) < std::abs(apart - sum);
        const double sign_c = inside && difference < 0 ? -1 : 1, sign_d = inside && difference >= 0 ? -1 : 1;
        solver_.add([=] { return new CirclesTouch(c, d, sign_c, sign_d); }, tag);
    }

    std::vector<double> values() const {
        std::vector<double> out;
        for (const double *u : unknowns_) out.push_back(*u);
        return out;
    }
    void set(const std::vector<double> &from) {
        for (std::size_t i = 0; i < from.size(); ++i) *unknowns_[i] = from[i];
    }
    bool small_change() const { // less than 1% of the sketch
        double extent = 0, most = 0;
        for (const Shape &s : points_.shapes)
            for (const double v : s.at) extent = std::max(extent, std::abs(v));
        for (std::size_t i = 0; i < targets_.size(); ++i) most = std::max(most, std::abs(targets_[i].second - start_values_[i]));
        for (const auto &[value, by] : shifts_) most = std::max(most, std::abs(by));
        return most < 0.01 * std::min(extent, 1.0); // an angle is at most a few radians
    }

    std::vector<Shape> current() const {
        std::vector<Shape> out = points_.shapes;
        for (std::size_t i = Points::kBuiltIn; i < out.size(); ++i) {
            for (std::size_t p = 0; p < points_in(out[i].kind); ++p) {
                const Point2 here = now(at({i, static_cast<int>(p)}));
                out[i].at[2 * p] = here.x, out[i].at[2 * p + 1] = here.y;
            }
            if (radii_[i]) out[i].at.back() = *radii_[i];
        }
        return out;
    }
    // Checks the result without the solver. Names what is wrong, if asked.
    bool sound(std::string *why = nullptr) const {
        const std::vector<Shape> shapes = current();
        const auto wrong = [&](const std::string &text) {
            if (why) *why = text;
            return false;
        };
        for (std::size_t i = Points::kBuiltIn; i < shapes.size(); ++i) {
            const Shape &s = shapes[i];
            for (const double v : s.at)
                if (!(std::abs(v) <= kLargest)) return wrong(s.name + " would move out of reach.");
            if (s.kind == Kind::Line && distance(s.point(0), s.point(1)) < kTolerance) return wrong(s.name + " would shrink to a point.");
            if (is_round(s.kind) && s.at.back() < kTolerance) return wrong(s.name + " would shrink to a point.");
            if (s.kind == Kind::Arc) {
                if (distance(s.point(1), s.point(2)) < kTolerance) return wrong(s.name + " would start and end in the same place.");
                for (const std::size_t end : {1u, 2u})
                    if (std::abs(distance(s.point(0), s.point(end)) - s.at.back()) > kTolerance) return wrong("An end of " + s.name + " would not lie on the arc.");
            }
        }
        for (std::size_t i = 0; i < refs_.size(); ++i) {
            const Constraint &c = drawing_.constraints[i];
            const double off = deviation(points_, shapes, c, refs_[i]);
            if (off <= kTolerance) continue;
            if (c.rule == Rule::Distance && refs_[i].size() == 2 && points_.is_line(refs_[i][0]) && points_.is_line(refs_[i][1]))
                return wrong(c.name + ": " + c.of[0] + " and " + c.of[1] + " are not parallel, so the distance between them is not clear. Add a parallel constraint, or use a point.");
            return wrong(describe(c) + " would be off by " + short_number(off) + " mm.");
        }
        return true;
    }

    std::vector<std::string> names(const std::vector<int> &tags, bool only_sizes) const {
        std::vector<std::string> out;
        for (std::size_t i = 0; i < drawing_.constraints.size(); ++i) {
            const Constraint &c = drawing_.constraints[i];
            const std::string text = describe(c);
            if (std::find(tags.begin(), tags.end(), static_cast<int>(i) + 1) != tags.end() && (!only_sizes || has_value(c.rule)) && std::find(out.begin(), out.end(), text) == out.end()) out.push_back(text);
        }
        return out;
    }

    // Finds out why there is no solution, and throws an Error that says so.
    [[noreturn]] void explain(const SplitSolver::Result &result, bool in_line, const std::vector<double> &start) {
        if (result.solved) { // a solution, but not one that can be used
            std::string why;
            sound(&why);
            throw Error("The constraints don't give a usable shape: " + why);
        }
        if (in_line) {
            // With the sizes as drawn, everything fits. If a size that has to change is already settled by others, that is why.
            set(start);
            for (std::size_t i = 0; i < targets_.size(); ++i) *targets_[i].first = start_values_[i];
            solver_.start_over();
            solver_.solve();
            for (const std::vector<int> &group : solver_.repeated_groups())
                if (std::any_of(group.begin(), group.end(), [&](int tag) { return std::find(target_tags_.begin(), target_tags_.end(), tag) != target_tags_.end(); }))
                    if (const auto against = names(group, false); against.size() > 1) throw Error("These constraints contradict each other: " + listed(against) + ". Change or delete one of them.");
        }
        if (const auto against = names(result.problem, false); against.size() > 1) throw Error("These constraints contradict each other: " + listed(against) + ". Change or delete one of them.");
        if (in_line && targets_.size() == 1 && shifts_.empty()) { // how far does it go?
            const auto [value, target] = targets_[0];
            const double from = start_values_[0];
            double works = 0, fails = 1;
            for (int i = 0; i < 10; ++i) {
                const double middle = (works + fails) / 2;
                set(start);
                *value = from;
                solver_.start_over();
                (solver_.solve().solved && solver_.change({{value, from + middle * (target - from)}}).solved ? works : fails) = middle;
            }
            const Constraint &c = drawing_.constraints[static_cast<std::size_t>(target_tags_[0]) - 1];
            if (has_value(c.rule) && works >= 0.01) {
                const double limit = std::abs(from + works * (target - from)) * (c.rule == Rule::Diameter ? 2 : 1);
                throw Error(describe(c) + " does not fit with the other constraints. About " + (c.rule == Rule::Angle ? short_number(limit * 180 / kPi) + " deg" : short_number(limit) + " mm") + " still works.");
            }
        }
        auto sizes = names(result.stuck, true);
        if (sizes.empty()) sizes = names(result.stuck, false);
        throw Error(sizes.empty() ? std::string("No shape that is drawn like this meets all constraints. Draw it closer to the result, or delete constraints.")
                                  : "No shape that is drawn like this fits " + listed(sizes) + ". Change one of them, or draw the shape closer to the result.");
    }

    // Rounds to 0.1 nm. Different systems calculate the last digits differently, and files should not depend on that.
    void snap() {
        const std::vector<double> exact = values();
        for (double *u : unknowns_) *u = std::round(*u * 1e10) / 1e10 + 0.0;
        if (!solver_.solve_not_needed() || !sound()) set(exact);
    }

    Solution finish() {
        Solution out;
        const SplitSolver::Analysis analysis = solver_.analyse();
        const std::set<const double *> loose(analysis.loose.begin(), analysis.loose.end());
        const std::vector<Shape> shapes = current();
        out.freedom = analysis.freedom;
        for (std::size_t i = Points::kBuiltIn; i < shapes.size(); ++i) {
            bool moves = radii_[i] && loose.count(radii_[i]);
            for (std::size_t p = 0; p < points_in(shapes[i].kind); ++p) {
                const GCS::Point here = at({i, static_cast<int>(p)});
                moves |= loose.count(here.x) || loose.count(here.y);
            }
            if (moves) out.loose.push_back(shapes[i].name);
            out.memory[shapes[i].name] = {points_.drawn[i], shapes[i].at};
            out.shapes.push_back(shapes[i]);
        }
        std::vector<int> repeated = analysis.repeated;
        std::sort(repeated.begin(), repeated.end());
        for (const int tag : repeated)
            if (tag > 0) out.repeated.push_back(drawing_.constraints[static_cast<std::size_t>(tag) - 1].name);
        return out;
    }

    const Drawing &drawing_;
    Points points_;
    std::vector<std::vector<Ref>> refs_;
    SplitSolver solver_;
    std::vector<GCS::Point> places_; // by number of the point that stands for all points linked to it
    std::vector<double *> radii_;    // by shape
    std::vector<double *> unknowns_;
    std::vector<std::pair<double *, double>> targets_, shifts_;
    std::vector<double> start_values_;
    std::vector<int> target_tags_;
    GCS::Point grip_{}; // the point that is dragged
};

} // namespace

struct Drag::Inside {
    Drawing drawing; // Task refers to it
    Task task;
    bool can_move = false;
    Inside(const Drawing &d, const Memory &memory) : drawing(d), task(drawing, memory) {}
};
Drag::Drag(const Drawing &drawing, const Memory &memory, const std::string &point) : in_(std::make_unique<Inside>(drawing, memory)) {
    in_->task.run();
    in_->can_move = in_->task.grab(point);
}
Drag::~Drag() = default;
bool Drag::can_move() const { return in_->can_move; }
void Drag::to(Point2 target) {
    if (in_->can_move) in_->task.drag_to(target);
}
Point2 Drag::point() const { return in_->task.grip(); }
std::vector<Shape> Drag::shapes() const { return in_->task.shapes(); }
Solution Drag::finish() { return in_->task.let_go(); }

bool has_value(Rule rule) { return rule >= Rule::Distance; }

Solution solve(const Drawing &drawing, const Memory &memory) {
    perf::Zone zone(perf::Subsystem::SketchSolver);
    if (drawing.shapes.size() > 5000 || drawing.constraints.size() > 10000) throw Error("A sketch can have 5,000 shapes and 10,000 constraints at most.");
    try {
        return Task(drawing, memory).run();
    } catch (const Error &) {
        zone.set_result(perf::Result::Failed);
        throw;
    }
}

std::vector<std::pair<std::string, std::string>> missing_joins(const Drawing &drawing, const Memory &memory, std::size_t first_new) {
    Points points(drawing, memory);
    std::vector<Ref> all;
    for (std::size_t i = 0; i < points.shapes.size(); ++i)
        for (std::size_t p = 0; p < (i < Points::kBuiltIn ? (i == 0) : points_in(points.shapes[i].kind)); ++p) all.push_back({i, static_cast<int>(p)});
    const auto text = [&](const Ref &r) {
        const auto parts = points.parts_of(r.shape);
        return points.shapes[r.shape].name + (parts.empty() ? "" : "." + parts[static_cast<std::size_t>(r.point)]);
    };
    // Sorted by position, so that only neighbours have to be compared.
    std::vector<std::size_t> order(all.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return points.place(all[a]).x < points.place(all[b]).x; });
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (std::size_t i = 0; i < order.size(); ++i)
        for (std::size_t k = i + 1; k < order.size() && points.place(all[order[k]]).x - points.place(all[order[i]]).x < kTolerance; ++k)
            if (distance(points.place(all[order[i]]), points.place(all[order[k]])) < kTolerance) pairs.emplace_back(std::min(order[i], order[k]), std::max(order[i], order[k]));
    std::sort(pairs.begin(), pairs.end());
    std::vector<std::pair<std::string, std::string>> out;
    std::set<std::size_t> joined; // one link per point is enough
    for (const auto &[a, b] : pairs) {
        if (all[b].shape < first_new + Points::kBuiltIn || points.linked(all[a], all[b]) || !joined.insert(b).second) continue;
        points.link(points.number(all[a]), points.number(all[b]));
        out.emplace_back(text(all[a]), text(all[b]));
    }
    return out;
}

std::vector<std::string> rectangle_parts(const std::string &name) { return {name + "_bottom", name + "_right", name + "_top", name + "_left", name + "_centre"}; }

void add_rectangle(Drawing &drawing, const std::string &name, Point2 corner, Point2 size, bool centred, bool construction) {
    if (!(size.x > 0 && size.y > 0)) throw Error("The sides of " + name + " must be longer than 0.");
    const double x[2] = {corner.x, corner.x + size.x}, y[2] = {corner.y, corner.y + size.y};
    const auto parts = rectangle_parts(name);
    drawing.shapes.push_back({parts[0], Kind::Line, {x[0], y[0], x[1], y[0]}, construction});
    drawing.shapes.push_back({parts[1], Kind::Line, {x[1], y[0], x[1], y[1]}, construction});
    drawing.shapes.push_back({parts[2], Kind::Line, {x[1], y[1], x[0], y[1]}, construction});
    drawing.shapes.push_back({parts[3], Kind::Line, {x[0], y[1], x[0], y[0]}, construction});
    for (std::size_t i = 0; i < 4; ++i) drawing.constraints.push_back({name, Rule::Coincident, {parts[i] + ".end", parts[(i + 1) % 4] + ".start"}});
    drawing.constraints.push_back({name, Rule::Horizontal, {parts[0], parts[2]}});
    drawing.constraints.push_back({name, Rule::Vertical, {parts[1], parts[3]}});
    if (!centred) return;
    drawing.shapes.push_back({parts[4], Kind::Point, {(x[0] + x[1]) / 2, (y[0] + y[1]) / 2}, true});
    drawing.constraints.push_back({name, Rule::Symmetric, {parts[0] + ".start", parts[2] + ".start", parts[4]}});
}

} // namespace cad::sketch
