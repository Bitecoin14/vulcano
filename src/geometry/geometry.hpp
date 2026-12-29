// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Everything the rest of the program needs from the geometry kernel. OCCT is not visible from outside this folder.
// All lengths are in mm and all angles in radians. Functions throw Error with a text for the user.
#pragma once
#include "edge_ref.hpp"
#include "profile.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cad::naming {
struct NamedShape;
}

namespace cad::geometry {

struct Measures;

// A solid whose faces have names, such as "hole1/side". Never changes once made, so copies are cheap and threads can share it.
class Shape {
public:
    Shape() = default;
    explicit Shape(naming::NamedShape shape);
    explicit operator bool() const { return data_ != nullptr; }
    const naming::NamedShape &get() const { return *data_; }

private:
    friend Measures measure(const Shape &shape);
    struct Known; // what was already measured. Shared by all copies, because a shape never changes
    std::shared_ptr<const naming::NamedShape> data_;
    std::shared_ptr<Known> known_;
};

// Face names: left/right (x), front/back (y), bottom/top (z).
Shape make_box(const Vec3 &corner, const Vec3 &size, const std::string &name);
// Face names: side, bottom, top.
Shape make_cylinder(const Vec3 &centre, const Vec3 &direction, double diameter, double height, const std::string &name);
// A cone or a truncated one; "top" can be 0. Face names: side, bottom, top.
Shape make_cone(const Vec3 &centre, const Vec3 &direction, double diameter, double top, double height, const std::string &name);
// A ring: "diameter" is measured between the centres of its tube, "thickness" is the diameter of the tube. Face name: surface.
Shape make_torus(const Vec3 &centre, const Vec3 &direction, double diameter, double thickness, const std::string &name);
// Face name: surface.
Shape make_sphere(const Vec3 &centre, double diameter, const std::string &name);

// A flat coordinate system in space, in which a sketch lies.
struct Frame {
    Vec3 origin, x{1, 0, 0}, y{0, 1, 0}, normal{0, 0, 1};
};
// The frame of a plane. Its origin is the point closest to the global origin. On a level plane, x points along the global x
// axis. On all others, y points upwards.
Frame frame_on(const Vec3 &point, const Vec3 &normal);
Frame face_frame(const Shape &shape, const std::string &face); // the normal points out of the body

// The smallest and largest distance of the shape from a point, along a direction of length 1. Can be a little too large.
std::pair<double, double> extent(const Shape &shape, const Vec3 &from, const Vec3 &direction);

// Solids from the outline of a sketch. "from" and "to" are positions along the normal, or angles around the axis; "to" can be
// the smaller one.
// Face names: "extrude1/side(sketch1/line1)", "extrude1/start" and "extrude1/end".
Shape extrude(const Frame &frame, const sketch::Profile &profile, double from, double to, const std::string &name, const std::string &sketch);
Shape revolve(const Frame &frame, const sketch::Profile &profile, sketch::Point2 point, sketch::Point2 direction, double from, double to, const std::string &name, const std::string &sketch);

// How far a tool must reach from this point to pass through the whole shape.
double reach(const Shape &shape, const Vec3 &from);

struct BooleanResult {
    Shape shape;
    std::vector<int> failed;    // numbers of tools for which the kernel gave a wrong result, even on the second try
    std::vector<int> no_effect; // numbers of tools that don't touch the body
};
BooleanResult cut(const Shape &base, const std::vector<Shape> &tools);
Shape join(const Shape &base, const Shape &tool);
Shape intersect(const Shape &base, const Shape &tool);

// The volume that two bodies have in common (feature IN-04). 0 if they only touch.
double overlap(const Shape &a, const Shape &b);

// Edges between two faces. More than one can fit.
std::vector<EdgeRef> edges_between(const Shape &shape, const std::string &face1, const std::string &face2);
std::vector<EdgeRef> edges_of(const Shape &shape, const std::string &face);

// Both name the new faces after the faces they lie between: "fillet1/round(box1/right|box1/top)".
Shape fillet(const Shape &shape, const std::vector<EdgeRef> &edges, double radius, const std::string &name);
struct Bevel {
    double distance = 0;   // on both faces, unless one of these is given
    double second = 0;     // on the other face
    double angle = 0;      // between the bevel and "side"
    std::string side;      // the face on which "distance" is measured
};
Shape chamfer(const Shape &shape, const std::vector<EdgeRef> &edges, const Bevel &bevel, const std::string &name);
// About how much memory it needs, in bytes.
std::size_t memory(const Shape &shape);
// The same for each of these, but without the parts that one before it has as well. Shapes that come from each other share most of them.
std::vector<std::size_t> own_memory(const std::vector<Shape> &shapes);

// A finished shape as bytes, with the names of its faces. Only the same version of the kernel should read it again.
struct Stored {
    std::string bytes;
    std::vector<std::string> names; // in the order of the faces
};
Stored store(const Shape &shape);
Shape restore(const Stored &stored);
std::string kernel_version();

std::vector<std::string> face_names(const Shape &shape);
// Several bodies as one shape, for measuring and export. They stay separate, and nothing is shared between them.
Shape together(const std::vector<Shape> &shapes);

struct Measures {
    double volume = 0, area = 0;
    Vec3 centre, low, high; // centre of mass, and the corners of the surrounding box
    int solids = 0, faces = 0, edges = 0;
};
Measures measure(const Shape &shape); // the same shape is only measured once

struct Issue {
    bool error; // otherwise only a warning
    std::string text;
};
// The model checks (feature ST-02): closed, valid, no slivers or gaps.
std::vector<Issue> check(const Shape &shape);

} // namespace cad::geometry
