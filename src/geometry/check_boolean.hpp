// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Finds wrong results of cuts, joins and intersections. The kernel sometimes returns them without any warning, see
// docs/M0-RESULTS.md.
#pragma once
#include <string>
#include <vector>

#include <TopoDS_Shape.hxx>

namespace cad {

// Volume in mm3. The accuracy is a share of the value. OCCT's version without an accuracy setting can be off by 0.02%
// where slanted holes meet a face, so it must not be used for anything that is shown or checked.
double accurate_volume(const TopoDS_Shape &shape, double accuracy = 1e-7);

enum class Operation { Cut, Join, Intersect };

// Tests a finished boolean without relying on the operation itself or on BRepCheck_Analyzer, which accepts wrong results.
// Shoots lines through every tool and compares, along the whole line, where there is material with where there should be.
// Returns the numbers of the tools (from 0) around which something is wrong.
std::vector<int> check_boolean(Operation operation, const TopoDS_Shape &base, const std::vector<TopoDS_Shape> &tools, const TopoDS_Shape &result,
                               int lines_per_tool = 12);

inline std::vector<int> check_cut(const TopoDS_Shape &base, const std::vector<TopoDS_Shape> &tools, const TopoDS_Shape &result) {
    return check_boolean(Operation::Cut, base, tools, result);
}

} // namespace cad
