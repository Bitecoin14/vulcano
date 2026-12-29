// SPDX-License-Identifier: LGPL-2.1-or-later
// Measuring (feature IN-01).
#pragma once
#include "geometry.hpp"

#include <optional>

namespace cad::geometry {

// What to measure: the name of a face, or two names with " & " between them for the edge where they meet, such as
// "box1/top & hole1/side".
struct Item {
    std::string kind;                 // "flat face", "cylinder", "line", "circle", ...
    int pieces = 1;                   // a face or edge can be interrupted by others
    double area = 0, length = 0;      // of all pieces; faces have an area and edges a length
    std::optional<double> radius;     // cylinders, spheres and circles; for a torus, of the tube
    std::optional<Vec3> direction;    // the normal of a flat face, otherwise the axis or the direction of the line
    std::optional<Vec3> position;     // a point on the plane or axis, or the centre
};
Item inspect(const Shape &shape, const std::string &what);

// One face, or one edge between two faces (feature AI-04).
struct Listed {
    std::vector<std::string> faces; // the name of the face, or of the two at the edge
    Item item;
    Vec3 position; // the middle of a face or line, or the centre of a circle. For edges, "near" finds them by it
    std::string corner; // of edges: "outside" like on a box, "inside" like in a pocket, or "smooth" like beside a fillet
    std::string round;  // of cylinders that go all the way round: "hole", or "shaft" if the material is inside
};
std::vector<Listed> list_faces(const Shape &shape); // one entry for each name
std::vector<Listed> list_edges(const Shape &shape); // one for each edge, without the seams of round faces

struct Between {
    double distance = 0; // the shortest one, and where it is
    Vec3 from, to;
    std::optional<double> angle;   // 0 to 90 deg, between planes, axes and lines
    std::optional<double> spacing; // if they are parallel: between the planes, axes or lines, however long they are
};
Between inspect(const Shape &shape, const std::string &first, const std::string &second);

} // namespace cad::geometry
