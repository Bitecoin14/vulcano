// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Pictures of a model (feature AI-05). Drawn by the processor, so they need no window, screen or graphics card and look the same
// everywhere. All views are parallel projections, as in a technical drawing.
#pragma once
#include "mesh.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cad::render {

struct Picture {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgb; // top row first
};
std::string png(const Picture &picture); // the content of a PNG file

struct Object {
    std::string name;
    std::shared_ptr<const geometry::MeshResult> mesh;
    Vec3 low, high;    // the exact corners of the surrounding box. Triangles are a little smaller than round things
    bool solid = true; // closed, with named faces and edges. Otherwise only triangles, whose sharp sides are drawn as edges
};

// front, back, left, right, top, bottom, and corner views: iso shows the front, right and top.
const std::vector<std::string> &view_names();

struct Options {
    std::string view = "iso";
    int width = 900, height = 700;
    bool labels = false;     // numbers on the faces; "tags" says which face each one is
    bool dimensions = false; // the overall size
    bool hidden = false;     // also draws edges behind the surface, dashed
    bool axes = true;        // shows in a corner which way x, y and z point
    std::vector<std::string> highlight; // names of faces or features to colour
    std::vector<std::string> zoom;      // names of faces or features that should fill the picture
};

struct Tag {
    int number = 0;
    std::string object, face;
};
struct Drawn {
    Picture picture;
    std::vector<Tag> tags;
    std::vector<std::string> sizes; // the dimensions in the picture, such as "120 mm"

    // For checking: what is seen in the middle of every pixel, and where the picture lies in space.
    std::vector<std::int32_t> seen;   // the position in "faces", or -1
    std::vector<Tag> faces;           // of all objects
    Vec3 centre, right, up, back;     // the point in the middle of the picture; "back" points to the viewer
    double pixels_per_mm = 0;
};
Drawn draw(const std::vector<Object> &objects, const Options &options);

} // namespace cad::render
