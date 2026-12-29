// SPDX-License-Identifier: LGPL-2.1-or-later
//
// How a document remembers an edge. Without OCCT, so that everybody can use it. geometry/naming.cpp makes these and finds the edges
// again.
#pragma once
#include <array>
#include <set>
#include <string>

namespace cad {

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

// What a document stores when an edge is picked: the names of the faces that meet there.
struct EdgeRef {
    std::set<std::string> faces;               // the faces meeting along the edge
    std::array<std::set<std::string>, 2> ends; // the other faces at each end
    int curve_type = 0;                        // the rest is only used if names cannot decide
    Vec3 position;                             // middle of a line, centre of a circle
    double length = 0;
};

} // namespace cad
