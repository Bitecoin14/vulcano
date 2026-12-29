// SPDX-License-Identifier: LGPL-2.1-or-later
// Sketch features and the solids made from them. Only used inside this folder.
#pragma once
#include "document.hpp"

namespace cad {

bool on_origin_plane(const Json &args); // otherwise the sketch lies on a face, and depends on the body

// Both take resolved values and throw Error. "bodies" are those that can have the face on which the sketch lies.
void solve_sketch(Feature &feature, const Json &args, const std::vector<Body> &bodies, const geometry::Frame *known_frame = nullptr);
geometry::Shape sweep_sketch(const Document &document, const Feature &feature, const Json &args, const geometry::Shape &body);

Json placed_json(const sketch::Memory &memory);
sketch::Memory placed_from_json(const Json &json);

} // namespace cad
