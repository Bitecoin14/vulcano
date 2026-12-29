// SPDX-License-Identifier: LGPL-2.1-or-later
//
// What a model contains and whether it is sound, as JSON. The command line and the AI server share this, so that both always say the same.
#pragma once
#include "document.hpp"

#include <string>
#include <vector>

namespace cad {

// The part's data, parameters with their values, features, bodies and design checks as they were entered.
Json describe_model(const Document &document);

struct ModelReport {
    bool sound = true;     // the geometry has no problems, so it may be exported
    bool as_wanted = true; // all design checks passed
    Json json;             // "ok" is only true if both are
};
// Checks the geometry and all design checks, and measures every body, sketch and mesh.
ModelReport check_model(const Document &document, std::vector<std::string> notes = {});

// Measures the faces and edges, and if there are two, what lies between them.
Json measure_items(const geometry::Shape &shape, const std::vector<std::string> &names);

Json point_json(const Vec3 &v);
std::string short_text(double value); // at most 6 decimals

} // namespace cad
