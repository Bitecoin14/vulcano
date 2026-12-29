// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Writes pictures as PNG files, for the prototypes that draw something.
#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace cad {
// Writes 8-bit RGB pixels (top row first, no padding). Returns false if the file could not be written.
bool write_png(const std::filesystem::path &path, int width, int height, const std::vector<std::uint8_t> &rgb);
} // namespace cad
