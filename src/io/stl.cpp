// SPDX-License-Identifier: LGPL-2.1-or-later
//
// STL files exist as text and as bytes, and nothing in them says reliably which one it is. Each triangle has its own three corners,
// so reading them means finding out which corners are the same point.
#include "stl.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "files.hpp"
#include "perf.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

namespace cad::io {
namespace {

static_assert(std::endian::native == std::endian::little);

using Corner = std::array<float, 3>;
struct CornerHash {
    std::size_t operator()(const Corner &c) const {
        std::uint64_t h = 14695981039346656037ull;
        for (const float f : c) h = (h ^ std::bit_cast<std::uint32_t>(f)) * 1099511628211ull;
        return static_cast<std::size_t>(h ^ h >> 32);
    }
};

struct Builder {
    geometry::Mesh mesh;
    std::unordered_map<Corner, std::uint32_t, CornerHash> known;
    double scale;

    std::uint32_t point(Corner c) {
        for (float &f : c) {
            if (!std::isfinite(f)) throw Error("The STL file is damaged: a coordinate is not a number.");
            if (f == 0) f = 0; // -0 and 0 are the same place
        }
        const auto [it, fresh] = known.try_emplace(c, static_cast<std::uint32_t>(mesh.points.size()));
        if (fresh) mesh.points.push_back({c[0] * scale, c[1] * scale, c[2] * scale});
        return it->second;
    }
    void triangle(const std::array<Corner, 3> &c) {
        const std::array<std::uint32_t, 3> t{point(c[0]), point(c[1]), point(c[2])};
        if (t[0] != t[1] && t[1] != t[2] && t[2] != t[0]) mesh.triangles.push_back(t);
    }
};

std::uint32_t binary_count(const std::string &content) { // 0 if it can't be a binary file
    if (content.size() < 84) return 0;
    std::uint32_t n = 0;
    std::memcpy(&n, content.data() + 80, 4);
    return content.size() >= 84 + 50ull * n ? n : 0;
}

struct Words {
    const std::string &text;
    std::size_t at = 0;
    std::string_view next() {
        const auto space = [&](std::size_t i) { return static_cast<unsigned char>(text[i]) <= ' '; };
        while (at < text.size() && space(at)) ++at;
        const std::size_t from = at;
        while (at < text.size() && !space(at)) ++at;
        return std::string_view(text).substr(from, at - from);
    }
};

} // namespace

bool looks_like_stl(const std::string &content) {
    // Some binary files start with "solid" as well, so the size decides first.
    if (const std::uint32_t n = binary_count(content); n > 0 && content.size() == 84 + 50ull * n) return true;
    return (content.rfind("solid", 0) == 0 && content.find("facet") != std::string::npos) || binary_count(content) > 0;
}

// A text file should start with "solid", but some programs begin files with bytes like that as well. So the size decides: a file
// with bytes has exactly 84 + 50 bytes for each triangle.
geometry::Mesh read_stl(const std::string &content, double scale) {
    perf::Zone zone(perf::Subsystem::ImportExport);
    Builder out{{}, {}, scale};
    const std::uint32_t n = binary_count(content);
    const bool text = content.rfind("solid", 0) == 0 && content.find("facet") != std::string::npos && !(n > 0 && content.size() == 84 + 50ull * n);
    if (!text) {
        if (n == 0) throw Error("The STL file is damaged, or it has no triangles.");
        out.mesh.triangles.reserve(n);
        for (std::uint32_t i = 0; i < n; ++i) {
            std::array<Corner, 3> c;
            std::memcpy(&c, content.data() + 84 + 50ull * i + 12, 36);
            out.triangle(c);
        }
    } else {
        Words words{content};
        std::array<Corner, 3> c{};
        std::size_t corners = 0;
        bool ended = false;
        for (std::string_view w = words.next(); !w.empty(); w = words.next()) {
            if (w == "vertex") {
                if (corners == 3) throw Error("The STL file is damaged: a facet has more than three corners.");
                for (float &f : c[corners]) {
                    std::string_view number = words.next();
                    if (!number.empty() && number[0] == '+') number.remove_prefix(1);
                    if (std::from_chars(number.data(), number.data() + number.size(), f).ec != std::errc()) throw Error("The STL file is damaged: \"" + std::string(number.substr(0, 40)) + "\" is not a coordinate.");
                }
                ++corners;
            } else if (w == "endsolid") ended = true;
            else if (w == "endfacet") {
                if (corners != 3) throw Error("The STL file is damaged: a facet has only " + std::to_string(corners) + " corners.");
                out.triangle(c);
                corners = 0;
            }
        }
        if (corners != 0 || !ended) throw Error("The STL file is cut short: its end is missing.");
    }
    if (out.mesh.triangles.empty()) throw Error("The STL file has no triangles.");
    return std::move(out.mesh);
}

std::string to_stl(const geometry::Mesh &mesh) {
    std::string out = "STL, unit mm"; // must not start with "solid"
    out.resize(80, ' ');
    const auto put = [&](const auto &value) { out.append(reinterpret_cast<const char *>(&value), sizeof value); };
    out.reserve(84 + 50 * mesh.triangles.size());
    put(static_cast<std::uint32_t>(mesh.triangles.size()));
    for (const auto &t : mesh.triangles) {
        const Vec3 &a = mesh.points[t[0]], &b = mesh.points[t[1]], &c = mesh.points[t[2]];
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z}, n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        const double length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z), k = length > 0 ? 1 / length : 0;
        for (const double value : {n.x * k, n.y * k, n.z * k, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z}) put(static_cast<float>(value));
        put(std::uint16_t{0});
    }
    return out;
}

StlReport export_stl(const geometry::Shape &shape, const std::filesystem::path &path, const geometry::MeshQuality &quality) {
    if (!shape) throw Error("There is no geometry to export.");
    perf::Zone zone(perf::Subsystem::ImportExport);
    const geometry::MeshResult made = geometry::make_mesh(shape, quality);
    write_safely(path, to_stl(made.mesh), false, [&](const std::string &file) {
        const geometry::Mesh back = read_stl(file);
        const geometry::MeshMeasures a = geometry::measure(made.mesh), b = geometry::measure(back);
        const double size = std::max({a.high.x - a.low.x, a.high.y - a.low.y, a.high.z - a.low.z});
        // STL stores about 7 digits, so tiny details far from the origin can fall together.
        // Bodies that touch share points in the file, so every body is checked on its own.
        std::size_t wrong = b.open;
        if (back.triangles.size() == made.mesh.triangles.size()) {
            const auto piece = geometry::pieces(made.mesh);
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> numbers;
            geometry::Mesh apart;
            for (std::size_t i = 0; i < piece.size(); ++i) {
                auto t = back.triangles[i];
                for (std::uint32_t &p : t) {
                    const auto [it, added] = numbers.try_emplace({piece[i], p}, static_cast<std::uint32_t>(apart.points.size()));
                    if (added) apart.points.push_back(back.points[p]);
                    p = it->second;
                }
                apart.triangles.push_back(t);
            }
            const geometry::MeshMeasures each = geometry::measure(apart);
            wrong += each.open + each.crowded;
        } else wrong += b.crowded;
        if (wrong) throw Error("The STL file was not written: its limited accuracy leaves " + std::to_string(wrong) + " sides open or used twice. Try a larger tolerance.");
        if (std::abs(a.volume - b.volume) > 1e-5 * a.volume + 1e-6 * size * a.area) throw Error("The STL file was not written: reading it back gave a volume of " + format(b.volume) + " mm3 instead of " + format(a.volume) + " mm3.");
    });
    return {made.mesh.triangles.size(), std::filesystem::file_size(path), made.deviation, geometry::measure(made.mesh).volume};
}

} // namespace cad::io
