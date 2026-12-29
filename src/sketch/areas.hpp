// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Finds every area that is closed in by the lines of a sketch, also where they cross (extends feature SK-06). A rectangle with a line
// across it has two. In contrast to find_profile(), open ends and crossings are no mistake here.
#pragma once
#include "profile.hpp"

#include <string>
#include <vector>

namespace cad::sketch {

struct Patch {
    Region region;                    // its border. The name of each edge is that of the shape it is a piece of
    std::vector<std::string> between; // the shapes along its border, each once, in alphabetical order
    double area = 0;                  // mm2
    bool pinched = false;             // the border touches itself in a point, so that a solid of it would hang together by a line
};

// No two of them overlap, and together they are everything that is closed in. The order depends only on the order of the shapes.
// Throws Error if two shapes lie on top of each other.
std::vector<Patch> find_areas(const std::vector<Shape> &shapes);

// The numbers in the last search, for checking them with Euler's formula: corners - pieces + areas = parts.
struct Counted {
    std::size_t corners = 0, pieces = 0, parts = 0; // parts: groups of lines that don't touch each other
};
std::vector<Patch> find_areas(const std::vector<Shape> &shapes, Counted &counted);

} // namespace cad::sketch
