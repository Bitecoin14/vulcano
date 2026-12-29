// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Finds faces and edges by description (feature AI-04), such as "vertical edges on the left" or "holes of 8 mm".
#pragma once
#include "document.hpp"

namespace cad {

const Definition &query_definition(); // what can be asked for

// Returns the names, and for edges the text that fillet and chamfer need to pick exactly this one.
Json find_geometry(const Document &document, const Json &query);

} // namespace cad
