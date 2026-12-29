// SPDX-License-Identifier: LGPL-2.1-or-later
// A small PNG writer on top of zlib, so that no picture library is needed.
#include "error.hpp"
#include "render.hpp"

#include <zlib.h>

namespace cad::render {
namespace {
void put32(std::string &out, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(v >> shift & 255);
}
void chunk(std::string &out, const char *type, const std::string &data) {
    put32(out, static_cast<std::uint32_t>(data.size()));
    const std::string body = type + data;
    out += body;
    put32(out, static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size()))));
}
} // namespace

std::string png(const Picture &p) {
    const std::size_t row = static_cast<std::size_t>(p.width) * 3, rows = static_cast<std::size_t>(p.height);
    if (p.width <= 0 || p.height <= 0 || p.rgb.size() != row * rows) throw Error("The picture is empty.");
    std::string raw;
    raw.reserve((row + 1) * rows);
    for (std::size_t y = 0; y < rows; ++y) {
        raw += '\2'; // every value as the difference from the one above it, which packs much better
        for (std::size_t x = 0; x < row; ++x) raw += static_cast<char>(p.rgb[y * row + x] - (y ? p.rgb[(y - 1) * row + x] : 0));
    }
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    std::string packed(size, '\0');
    if (compress2(reinterpret_cast<Bytef *>(packed.data()), &size, reinterpret_cast<const Bytef *>(raw.data()), static_cast<uLong>(raw.size()), 6) != Z_OK) throw Error("The picture could not be packed.");
    packed.resize(size);

    std::string out = "\x89PNG\r\n\x1a\n", header;
    put32(header, static_cast<std::uint32_t>(p.width));
    put32(header, static_cast<std::uint32_t>(p.height));
    header += std::string("\x08\x02\x00\x00\x00", 5); // 8 bits, RGB
    chunk(out, "IHDR", header);
    chunk(out, "IDAT", packed);
    chunk(out, "IEND", {});
    return out;
}
} // namespace cad::render
