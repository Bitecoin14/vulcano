// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Names for a few container types of OCCT.
#pragma once
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <TCollection_AsciiString.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

namespace cad {
// OCCT 8 replaces its older names for these, such as TopTools_IndexedMapOfShape.
using ShapeList = NCollection_List<TopoDS_Shape>;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using ShapeToShapes = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;
using StringPairs = NCollection_IndexedDataMap<TCollection_AsciiString, TCollection_AsciiString>;
} // namespace cad
