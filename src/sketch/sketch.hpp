// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Sketches (features SK-02 to SK-05): flat shapes and the constraints between them. Lengths are in mm and angles in radians.
//
// Shapes start where they are drawn. Constraints then move them, as little as possible. Without constraints everything stays
// exactly where it was drawn. Functions throw Error with a text for the user.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cad::sketch {

struct Point2 {
    double x = 0, y = 0;
};

enum class Kind { Point, Line, Circle, Arc };

struct Shape {
    std::string name;
    Kind kind = Kind::Point;
    std::vector<double> at;    // point: x, y. Line: start, end. Circle: centre, radius. Arc: centre, start, end, radius.
    bool construction = false; // other shapes can refer to it, but it is not part of the outline
    bool clockwise = false;    // arcs: the way from start to end

    Point2 point(std::size_t number) const { return {at[2 * number], at[2 * number + 1]}; }
};

enum class Rule {
    Coincident, Horizontal, Vertical, Parallel, Perpendicular, Tangent, Equal, Concentric, Symmetric, Midpoint, Fixed,
    Distance, DistanceX, DistanceY, Angle, Radius, Diameter
};
bool has_value(Rule rule);

// "of" names shapes or their points: "line1", "line1.start", "line1.end", "circle1.centre", "origin", "x_axis", "y_axis".
struct Constraint {
    std::string name;
    Rule rule = Rule::Coincident;
    std::vector<std::string> of;
    double value = 0;
};

struct Drawing {
    std::vector<Shape> shapes;
    std::vector<Constraint> constraints;
};

// Where the last solve left each shape, and where it was drawn at that time. The next solve starts there, so that a sketch moves
// to its new shape instead of jumping to another one that also fits. This is stored in the file.
struct Placed {
    std::vector<double> drawn, now;
};
using Memory = std::map<std::string, Placed>;

struct Solution {
    std::vector<Shape> shapes;         // in their final position
    int freedom = 0;                   // how many values can still move
    std::vector<std::string> loose;    // shapes that can still move
    std::vector<std::string> repeated; // constraints that say nothing new
    Memory memory;
};

// Throws Error if the constraints contradict each other or can't be met. Every constraint is checked again afterwards, with
// formulas that don't depend on the solver.
Solution solve(const Drawing &drawing, const Memory &memory = {});

// Moves one point of a solved sketch while a mouse button is down (feature SK-07). Everything linked to it follows, and all constraints
// hold at every step.
class Drag {
public:
    // "point" as in constraints, such as "line1.end". Throws Error if there is no such point, or if the sketch has no solution.
    Drag(const Drawing &drawing, const Memory &memory, const std::string &point);
    ~Drag();
    bool can_move() const;             // false if the constraints hold the point where it is
    void to(Point2 target);            // brings the point as near to it as the constraints allow
    Point2 point() const;              // where it is now
    std::vector<Shape> shapes() const; // where everything is now
    Solution finish();                 // the next solve() with this memory finds everything in place

private:
    struct Inside;
    std::unique_ptr<Inside> in_;
};

// Pairs of points that lie in the same place but are not linked yet, so that an outline stays closed when it changes. Only
// pairs with a point of the shapes from "first_new" on.
std::vector<std::pair<std::string, std::string>> missing_joins(const Drawing &drawing, const Memory &memory, std::size_t first_new = 0);

// Four lines called name_bottom, name_right, name_top and name_left, which stay a rectangle. With "centred", also a point called
// name_centre that stays in the middle.
void add_rectangle(Drawing &drawing, const std::string &name, Point2 corner, Point2 size, bool centred, bool construction);
std::vector<std::string> rectangle_parts(const std::string &name);

} // namespace cad::sketch
