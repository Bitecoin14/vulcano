// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Surfaces made of triangles: for pictures, for 3D printing, and as imported STL files.
#pragma once
#include "geometry.hpp"

#include <array>
#include <cstdint>

namespace cad::geometry {

// A surface made of triangles. The corners run counter-clockwise when seen from outside.
struct Mesh {
    std::vector<Vec3> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};

struct MeshMeasures {
    double volume = 0, area = 0;
    Vec3 low, high;
    std::size_t open = 0;    // sides of triangles without a neighbour that runs the other way
    std::size_t crowded = 0; // sides where more than two triangles meet; normal where closed bodies touch
    std::size_t pieces = 0; // parts that are not connected
};
MeshMeasures measure(const Mesh &mesh);
std::vector<std::uint32_t> pieces(const Mesh &mesh); // for every triangle, the number of the connected piece it belongs to

struct MeshQuality {
    double tolerance = 0.05; // largest distance between the triangles and the real surface, in mm
    double angle = 0.26;     // largest turn between neighbouring triangles, about 15 deg
};
struct MeshResult {
    Mesh mesh;
    double deviation = 0; // the largest distance found
    std::vector<std::string> names;                // of the faces
    std::vector<std::uint32_t> face;               // for every triangle, the number of its name
    std::vector<std::vector<std::uint32_t>> lines; // the points along every edge, without the seams of round faces
};
// Checks the finished mesh: closed, close enough to the surface everywhere, and the right volume. Throws Error otherwise.
MeshResult make_mesh(const Shape &shape, const MeshQuality &quality);

} // namespace cad::geometry
