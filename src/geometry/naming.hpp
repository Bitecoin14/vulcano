// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Stable references (feature DC-06, tested in prototype S1).
//
// Faces are named by where they came from, for example "extrude1/side(sketch1/l3)".
// Edges are named by the faces that meet along them, and told apart by the faces at their two ends.
// If names cannot decide, exact geometry may. If that fails too, the result says so: it never guesses.
#pragma once
#include "edge_ref.hpp"

#include <string>
#include <unordered_map>
#include <vector>

#include <BRepBuilderAPI_MakeShape.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

namespace cad::naming {

using FaceNames = std::unordered_map<TopoDS_Shape, std::string, TopTools_ShapeMapHasher, TopTools_ShapeMapHasher>;

struct NamedShape {
    TopoDS_Shape shape;
    FaceNames names;
};

enum class Status {
    Found,     // one edge
    Split,     // the original edge is now several pieces; all are returned
    Lost,      // the edge no longer exists
    Ambiguous  // several edges fit equally well; the user must choose
};

struct Resolution {
    Status status = Status::Lost;
    std::vector<TopoDS_Edge> edges; // for Ambiguous: the candidates to offer
    bool used_geometry = false;
};

const char *to_string(Status status);

// A line's middle or a circle's centre.
gp_Pnt edge_position(const TopoDS_Edge &edge);

EdgeRef make_ref(const NamedShape &model, const TopoDS_Edge &edge);
Resolution resolve(const EdgeRef &ref, const NamedShape &model);

struct Source {
    const NamedShape &shape;
    std::string prefix; // put in front of the names of its faces
};

// Carries names through an operation using the history OCCT records. If two sources create the same face, the earlier
// source in the list names it. The result never depends on anything that can change between two runs.
FaceNames carry_names(BRepBuilderAPI_MakeShape &operation, const std::vector<Source> &sources);

// Faces of the result that ended up without a name. Should always be empty.
int count_unnamed(const NamedShape &model);

} // namespace cad::naming
