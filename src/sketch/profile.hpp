// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Finds the closed outlines in a sketch (feature SK-06): which lines form a loop, and which loops are holes in others.
#pragma once
#include "sketch.hpp"

namespace cad::sketch {

// A piece of an outline, in the direction in which the outline runs.
struct Edge {
    std::string name;
    Kind kind = Kind::Line;
    Point2 from, to, centre;
    double radius = 0;
    bool left_turn = true; // arcs and circles: counter-clockwise

    double sweep() const; // the angle an arc turns, negative for clockwise
};
using Loop = std::vector<Edge>;

struct Region {
    Loop outer;              // counter-clockwise
    std::vector<Loop> holes; // clockwise
};

struct Profile {
    std::vector<Region> regions;
};

// Throws Error that names the shapes and the place if an outline is open, branches, crosses itself or touches another one.
Profile find_profile(const std::vector<Shape> &shapes);

// Exact area in mm2, and the area times the position of its centre.
struct Area {
    double area = 0, moment_x = 0, moment_y = 0;
};
Area measure(const Loop &loop);
Area measure(const Profile &profile);

// The smallest and largest signed distance to a line through "point"; positive is on the left of "direction".
std::pair<double, double> reach(const Profile &profile, Point2 point, Point2 direction);

} // namespace cad::sketch
