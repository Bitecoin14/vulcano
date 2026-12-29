// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Exact formulas for lines, circles and arcs: where they cross, what lies on them, and what lies inside a loop of them. Used to find
// outlines and areas.
#pragma once
#include "sketch.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace cad::sketch {

constexpr double kSame = 1e-6;    // mm; points closer than this are one point
constexpr double kNearEnd = 1e-3; // mm; where two shapes touch smoothly, rounding moves their crossing point this far

inline double distance(Point2 a, Point2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
inline double cross(Point2 a, Point2 b) { return a.x * b.y - a.y * b.x; }
inline double dot(Point2 a, Point2 b) { return a.x * b.x + a.y * b.y; }
inline Point2 operator-(Point2 a, Point2 b) { return {a.x - b.x, a.y - b.y}; }
inline Point2 operator+(Point2 a, Point2 b) { return {a.x + b.x, a.y + b.y}; }

std::string place(Point2 p); // "(12.5, 3)", for messages

// A shape or a piece of it, in the direction in which an outline runs.
struct Edge {
    std::string name;
    Kind kind = Kind::Line;
    Point2 from, to, centre;
    double radius = 0;
    bool left_turn = true; // arcs and circles: counter-clockwise

    double sweep() const; // the angle an arc turns, negative for clockwise
};
using Loop = std::vector<Edge>;

// Without points and construction shapes.
std::vector<Edge> edges_of(const std::vector<Shape> &shapes);

Point2 middle(const Edge &e);
bool on_arc(const Edge &e, Point2 p);           // for a point on the circle: is it within the arc?
double length(const Edge &e);
double along(const Edge &e, Point2 p);          // how far from the start a point on the edge is. Circles start at angle 0
double distance(const Edge &e, Point2 p);       // to the nearest point of the edge
void turn_around(Loop &loop);

struct Box {
    double x0, y0, x1, y1;
};
Box box_of(const Edge &e);
inline bool apart(const Box &a, const Box &b) { return a.x1 < b.x0 - kSame || b.x1 < a.x0 - kSame || a.y1 < b.y0 - kSame || b.y1 < a.y0 - kSame; }

// Points where two edges cross or touch. If they run along each other, the middle of that stretch, and "overlap" is set.
std::vector<Point2> meet(const Edge &a, const Edge &b, bool &overlap);

// Is the point inside the closed loop? Not reliable for points closer than kSame to the loop itself.
bool contains(const Loop &loop, Point2 p);

} // namespace cad::sketch
