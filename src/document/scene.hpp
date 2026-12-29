// SPDX-License-Identifier: LGPL-2.1-or-later
//
// From a part to the things that src/render can draw.
#pragma once
#include "document.hpp"
#include "render.hpp"

namespace cad {
// Everything in the part that can be drawn, as triangles that look smooth in a picture of this many pixels. If "body" is not
// empty, only this one. "angle" is the largest turn between two triangles, see MeshQuality.
std::vector<render::Object> scene(const Document &document, int pixels, const std::string &body = {}, double angle = 0.26);

// A small picture for file managers and lists of parts, as the content of a PNG file. Empty if there is nothing to draw.
std::string thumbnail(const Document &document);
} // namespace cad
