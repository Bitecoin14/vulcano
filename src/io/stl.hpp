// SPDX-License-Identifier: LGPL-2.1-or-later
//
// STL files (feature IO-03): nothing but triangles, for 3D printing.
#pragma once
#include "mesh.hpp"

#include <filesystem>
#include <string>

namespace cad::io {

// Reads a binary or text STL file. STL files have no unit; "scale" is the length of one in mm. Corners in the same place become
// one point, and triangles without an area are left out.
geometry::Mesh read_stl(const std::string &content, double scale = 1);
bool looks_like_stl(const std::string &content);

std::string to_stl(const geometry::Mesh &mesh); // binary

struct StlReport {
    std::size_t triangles = 0;
    std::uintmax_t bytes = 0;
    double deviation = 0; // largest distance from the real surface, in mm
    double volume = 0;    // measured on the file, not on the model
};
// Makes the triangles, checks them, reads the finished file back and compares it. Throws Error and writes nothing if anything is
// wrong. The unit is mm.
StlReport export_stl(const geometry::Shape &shape, const std::filesystem::path &path, const geometry::MeshQuality &quality);

} // namespace cad::io
