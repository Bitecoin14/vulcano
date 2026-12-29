// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Draws the triangles one after the other into a picture of twice the size, and keeps for every point only what is nearest to the
// viewer (a depth buffer). Edges, dimensions and axes follow, then the picture is made half as large. Numbers are rounded on the
// way, so that every computer draws the same picture.
#include "render.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "perf.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>

namespace cad::render {
namespace {

constexpr int kFine = 2; // drawn this many times larger and then averaged, for smooth edges
constexpr double kNothing = -std::numeric_limits<double>::infinity();

Vec3 operator+(const Vec3 &a, const Vec3 &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3 &a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3 &a, const Vec3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 unit(const Vec3 &a) {
    const double n = std::sqrt(dot(a, a));
    return n > 0 ? a * (1 / n) : a;
}

using Colour = std::array<double, 3>;
constexpr Colour kPaper{255, 255, 255}, kInk{32, 38, 46}, kFaint{120, 128, 140}, kMarked{255, 150, 40}, kMeasure{0, 90, 170};
constexpr std::array<Colour, 6> kBodies{{{168, 188, 210}, {206, 190, 150}, {160, 200, 168}, {214, 168, 168}, {186, 174, 214}, {160, 202, 206}}};

struct Look {
    const char *name;
    Vec3 back, up;
};
const std::vector<Look> &looks() {
    static const std::vector<Look> all{
        {"iso", {1, -1, 1}, {0, 0, 1}},       {"front", {0, -1, 0}, {0, 0, 1}},     {"back", {0, 1, 0}, {0, 0, 1}},           {"left", {-1, 0, 0}, {0, 0, 1}},
        {"right", {1, 0, 0}, {0, 0, 1}},      {"top", {0, 0, 1}, {0, 1, 0}},        {"bottom", {0, 0, -1}, {0, -1, 0}},       {"iso_left", {-1, -1, 1}, {0, 0, 1}},
        {"iso_back", {1, 1, 1}, {0, 0, 1}},   {"iso_back_left", {-1, 1, 1}, {0, 0, 1}}, {"iso_below", {1, -1, -1}, {0, 0, 1}},
    };
    return all;
}

struct Point {
    double x = 0, y = 0, depth = 0; // depth grows towards the viewer
};

// "hole1" stands for all its faces, and a full name for one.
bool named(const std::string &face, const std::string &object, const std::vector<std::string> &names) {
    return std::any_of(names.begin(), names.end(), [&](const std::string &n) {
        const std::string owner = face.substr(0, face.find('/'));
        return n == face || n == object || owner == n || owner.starts_with(n + ".");
    });
}

class Canvas {
public:
    Canvas(int width, int height)
        : width(width), height(height), colour(count(), kPaper), depth(count(), kNothing), face(count(), -1) {}
    std::size_t count() const { return static_cast<std::size_t>(width) * static_cast<std::size_t>(height); }
    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }

    // Fills the triangle where nothing closer is there yet. "light" is the brightness at the corners.
    void triangle(const std::array<Point, 3> &p, const std::array<double, 3> &light, const Colour &c, std::int32_t id) {
        const double area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
        if (area == 0) return;
        const auto [left, right] = std::minmax({p[0].x, p[1].x, p[2].x});
        const auto [top, bottom] = std::minmax({p[0].y, p[1].y, p[2].y});
        if (right < 0 || bottom < 0 || left > width || top > height) return;
        const int x0 = static_cast<int>(std::max(0.0, std::floor(left))), x1 = static_cast<int>(std::min<double>(width - 1, std::ceil(right)));
        const int y0 = static_cast<int>(std::max(0.0, std::floor(top))), y1 = static_cast<int>(std::min<double>(height - 1, std::ceil(bottom)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double a = ((p[1].x - px) * (p[2].y - py) - (p[2].x - px) * (p[1].y - py)) / area;
                const double b = ((p[2].x - px) * (p[0].y - py) - (p[0].x - px) * (p[2].y - py)) / area;
                const double d = 1 - a - b;
                if (a < 0 || b < 0 || d < 0) continue;
                const double z = a * p[0].depth + b * p[1].depth + d * p[2].depth;
                const std::size_t i = at(x, y);
                if (z <= depth[i]) continue;
                const double l = a * light[0] + b * light[1] + d * light[2];
                depth[i] = z, face[i] = id, colour[i] = {c[0] * l, c[1] * l, c[2] * l};
            }
    }

    // Whether a point on an edge can be seen. The faces beside an edge can be steep, so the pixels around it count as well.
    bool visible(const Point &p, double slack) const {
        const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (inside(x + dx, y + dy) && depth[at(x + dx, y + dy)] <= p.depth + slack) return true;
        return false;
    }

    void dot(double x, double y, double radius, const Colour &c) {
        for (int j = static_cast<int>(std::floor(y - radius)); j <= static_cast<int>(std::ceil(y + radius)); ++j)
            for (int i = static_cast<int>(std::floor(x - radius)); i <= static_cast<int>(std::ceil(x + radius)); ++i)
                if (inside(i, j) && (i + 0.5 - x) * (i + 0.5 - x) + (j + 0.5 - y) * (j + 0.5 - y) <= radius * radius) colour[at(i, j)] = c;
    }

    enum class Style { Visible, Hidden, Always };
    void line(const Point &a, const Point &b, double radius, const Colour &c, Style style, double slack = 0) {
        const double length = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)); // hypot is not the same everywhere
        const double far = 4.0 * (width + height);
        if (!(std::abs(a.x) < far && std::abs(a.y) < far && std::abs(b.x) < far && std::abs(b.y) < far)) return; // far outside, when zoomed in
        const int steps = std::max(1, static_cast<int>(std::ceil(length)));
        for (int i = 0; i <= steps; ++i) {
            const double t = static_cast<double>(i) / steps;
            const Point p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.depth + (b.depth - a.depth) * t};
            if (style == Style::Visible && !visible(p, slack)) continue;
            if (style == Style::Hidden && (visible(p, slack) || static_cast<int>(length * t) / (5 * kFine) % 2)) continue;
            dot(p.x, p.y, radius, c);
        }
    }

    int width, height;
    std::vector<Colour> colour;
    std::vector<double> depth;
    std::vector<std::int32_t> face;
};

// Letters of 5 x 7 dots, one number per row. Only those that are needed.
const std::map<char, std::array<int, 7>> &letters() {
    static const std::map<char, std::array<int, 7>> all{
        {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},    {'2', {14, 17, 1, 2, 4, 8, 31}},    {'3', {31, 2, 4, 2, 1, 17, 14}}, {'4', {2, 6, 10, 18, 31, 2, 2}},
        {'5', {31, 16, 30, 1, 1, 17, 14}},   {'6', {6, 8, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 8, 8, 8}},      {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}},
        {'.', {0, 0, 0, 0, 0, 12, 12}},      {'-', {0, 0, 0, 31, 0, 0, 0}},     {'m', {0, 0, 26, 21, 21, 21, 21}},  {'x', {0, 0, 17, 10, 4, 10, 17}}, {'y', {0, 0, 17, 17, 15, 1, 14}},
        {'z', {0, 0, 31, 2, 4, 8, 31}},      {' ', {}},                         {'e', {0, 0, 14, 17, 31, 16, 14}}, {'+', {0, 4, 4, 31, 4, 4, 0}},
    };
    return all;
}

struct Box {
    int left, top, right, bottom;
    bool meets(const Box &o) const { return left < o.right && o.left < right && top < o.bottom && o.top < bottom; }
};
constexpr int kZoom = 2; // size of the letters
int text_width(const std::string &text) { return static_cast<int>(text.size()) * 6 * kZoom - kZoom; }

// Text on a small field, around the middle (x, y).
Box write(Picture &p, int x, int y, const std::string &text, const Colour &ink, const Colour &field, bool frame) {
    const int w = text_width(text), h = 7 * kZoom, gap = 4;
    const Box box{x - w / 2 - gap, y - h / 2 - gap, x - w / 2 + w + gap, y - h / 2 + h + gap};
    const auto set = [&](int i, int j, const Colour &c) {
        if (i < 0 || j < 0 || i >= p.width || j >= p.height) return;
        const std::size_t k = (static_cast<std::size_t>(j) * static_cast<std::size_t>(p.width) + static_cast<std::size_t>(i)) * 3;
        for (std::size_t n = 0; n < 3; ++n) p.rgb[k + n] = static_cast<std::uint8_t>(c[n]);
    };
    for (int j = box.top; j < box.bottom; ++j)
        for (int i = box.left; i < box.right; ++i) set(i, j, frame && (j == box.top || i == box.left || j == box.bottom - 1 || i == box.right - 1) ? ink : field);
    for (std::size_t n = 0; n < text.size(); ++n) {
        const auto letter = letters().find(text[n]);
        if (letter == letters().end()) continue;
        for (int row = 0; row < 7 * kZoom; ++row)
            for (int column = 0; column < 5 * kZoom; ++column)
                if (letter->second[static_cast<std::size_t>(row / kZoom)] >> (4 - column / kZoom) & 1) set(x - w / 2 + static_cast<int>(n) * 6 * kZoom + column, y - h / 2 + row, ink);
    }
    return box;
}

struct Note {
    double x, y;
    std::string text;
    Colour ink;
};

// The lines that have to be drawn for one object: its edges, and where a round face turns away from the viewer.
std::vector<std::array<std::uint32_t, 2>> outlines(const Object &object, const std::vector<Vec3> &normals, const Vec3 &back) {
    const geometry::MeshResult &m = *object.mesh;
    std::vector<std::array<std::uint32_t, 2>> out;
    for (const auto &line : m.lines)
        for (std::size_t i = 1; i < line.size(); ++i) out.push_back({line[i - 1], line[i]});
    struct Side {
        std::uint32_t a, b, triangle;
        bool operator<(const Side &o) const { return a != o.a ? a < o.a : b != o.b ? b < o.b : triangle < o.triangle; }
    };
    std::vector<Side> sides;
    sides.reserve(m.mesh.triangles.size() * 3);
    for (std::uint32_t t = 0; t < m.mesh.triangles.size(); ++t)
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = m.mesh.triangles[t][k], b = m.mesh.triangles[t][(k + 1) % 3];
            sides.push_back({std::min(a, b), std::max(a, b), t});
        }
    std::sort(sides.begin(), sides.end());
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i + 1;
        while (end < sides.size() && sides[end].a == sides[i].a && sides[end].b == sides[i].b) ++end;
        const Vec3 &n = normals[sides[i].triangle];
        if (end - i == 2) {
            const Vec3 &o = normals[sides[i + 1].triangle];
            constexpr double edge_on = 1e-9; // not 0, because the last digit differs between systems
            const bool turns = (dot(n, back) > edge_on) != (dot(o, back) > edge_on) && (!object.solid || m.face[sides[i].triangle] == m.face[sides[i + 1].triangle]);
            const bool sharp = !object.solid && dot(n, o) < 0.85; // more than about 30 deg
            if (turns || sharp) out.push_back({sides[i].a, sides[i].b});
        } else if (!object.solid) out.push_back({sides[i].a, sides[i].b});
        i = end;
    }
    return out;
}

} // namespace

const std::vector<std::string> &view_names() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> names;
        for (const Look &l : looks()) names.emplace_back(l.name);
        return names;
    }();
    return all;
}

Drawn draw(const std::vector<Object> &objects, const Options &options) {
    perf::Zone zone(perf::Subsystem::Rendering);
    const auto look = std::find_if(looks().begin(), looks().end(), [&](const Look &l) { return l.name == options.view; });
    if (look == looks().end()) throw Error("There is no view called \"" + options.view + "\"." + did_you_mean(options.view, view_names()) + " Possible are " + listed(view_names(), 20) + ".");
    if (options.width < 100 || options.height < 100 || options.width > 4000 || options.height > 4000) throw Error("A picture must be 100 to 4000 pixels wide and high.");

    Drawn out;
    out.back = unit(look->back);
    out.right = unit(cross(look->up, out.back));
    out.up = cross(out.back, out.right);

    // What has to fit into the picture.
    std::vector<std::string> known;
    Vec3 low{1e300, 1e300, 1e300}, high{-1e300, -1e300, -1e300};
    double left = 1e300, right = -1e300, bottom = 1e300, top = -1e300;
    std::vector<int> first_face;
    for (const Object &o : objects) {
        const geometry::MeshResult &m = *o.mesh;
        first_face.push_back(static_cast<int>(out.faces.size()));
        for (const std::string &name : m.names) out.faces.push_back({0, o.name, name}), known.push_back(name), known.push_back(name.substr(0, name.find('/')));
        for (std::size_t t = 0; t < m.mesh.triangles.size(); ++t)
            for (const std::uint32_t i : m.mesh.triangles[t]) {
                const Vec3 &p = m.mesh.points[i];
                if (!options.zoom.empty() && !named(m.names[m.face[t]], o.name, options.zoom)) continue;
                const double x = dot(p, out.right), y = dot(p, out.up);
                left = std::min(left, x), right = std::max(right, x), bottom = std::min(bottom, y), top = std::max(top, y);
            }
        low = {std::min(low.x, o.low.x), std::min(low.y, o.low.y), std::min(low.z, o.low.z)};
        high = {std::max(high.x, o.high.x), std::max(high.y, o.high.y), std::max(high.z, o.high.z)};
    }
    for (const auto *names : {&options.highlight, &options.zoom})
        for (const std::string &n : *names)
            if (std::none_of(out.faces.begin(), out.faces.end(), [&](const Tag &f) { return named(f.face, f.object, {n}); })) throw Error("There is no face or feature called \"" + n + "\" in the picture." + did_you_mean(n, known));
    if (left > right) throw Error("There is nothing to draw yet.");

    const bool measured = options.dimensions && options.zoom.empty(); // the overall size makes no sense for a detail
    if (measured) // the dimensions lie beside the surrounding box
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 p{corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z};
            const double x = dot(p, out.right), y = dot(p, out.up);
            left = std::min(left, x), right = std::max(right, x), bottom = std::min(bottom, y), top = std::max(top, y);
        }
    const double wide = std::max(right - left, 1e-6), tall = std::max(top - bottom, 1e-6);
    const double room = std::min(options.width, options.height) * (options.zoom.empty() ? 0.07 : 0.2) + (measured ? 60 : 0);
    out.pixels_per_mm = std::min((options.width - 2 * room) / wide, (options.height - 2 * room) / tall);
    out.centre = out.right * ((left + right) / 2) + out.up * ((top + bottom) / 2) + out.back * dot((low + high) * 0.5, out.back);

    Canvas canvas(options.width * kFine, options.height * kFine);
    const double scale = out.pixels_per_mm * kFine;
    const auto project = [&](const Vec3 &p) {
        const Vec3 d = p - out.centre;
        // Without the last digits, which can differ between systems and would decide about points exactly between two pixels.
        const auto steady = [](double v) { return std::round(v * 65536) / 65536; };
        return Point{steady(canvas.width / 2.0 + dot(d, out.right) * scale), steady(canvas.height / 2.0 - dot(d, out.up) * scale), steady(dot(d, out.back))};
    };
    // Our own light, from the top left of the viewer. The three sides of a box then look different.
    const Vec3 lamp = unit(out.right * -0.35 + out.up * 0.55 + out.back * 0.75);
    const auto brightness = [&](const Vec3 &n) { return 0.52 + 0.53 * std::max(0.0, dot(n, lamp)); };

    std::vector<std::vector<std::array<std::uint32_t, 2>>> lines;
    std::vector<std::vector<Point>> projected;
    for (std::size_t k = 0; k < objects.size(); ++k) {
        const geometry::MeshResult &m = *objects[k].mesh;
        std::vector<Point> &points = projected.emplace_back();
        points.reserve(m.mesh.points.size());
        for (const Vec3 &p : m.mesh.points) points.push_back(project(p));
        std::vector<Vec3> flat;
        flat.reserve(m.mesh.triangles.size());
        std::unordered_map<std::uint64_t, Vec3> round; // the average direction of a face at each of its points
        const auto key = [&](std::size_t t, std::size_t c) { return static_cast<std::uint64_t>(m.face[t]) << 32 | m.mesh.triangles[t][c]; };
        for (std::size_t t = 0; t < m.mesh.triangles.size(); ++t) {
            const auto &[a, b, c] = m.mesh.triangles[t];
            const Vec3 n = cross(m.mesh.points[b] - m.mesh.points[a], m.mesh.points[c] - m.mesh.points[a]);
            flat.push_back(n);
            if (!objects[k].solid) continue;
            for (std::size_t i = 0; i < 3; ++i) {
                Vec3 &sum = round[key(t, i)];
                sum = sum + n;
            }
        }
        for (std::size_t t = 0; t < m.mesh.triangles.size(); ++t) {
            const double facing = dot(flat[t], out.back);
            if (objects[k].solid && facing <= 0) continue; // the back of a closed body is never seen
            const Vec3 plain = unit(flat[t]) * (facing < 0 ? -1.0 : 1.0);
            std::array<double, 3> light{};
            std::array<Point, 3> corners;
            for (std::size_t i = 0; i < 3; ++i) {
                light[i] = brightness(objects[k].solid ? unit(round[key(t, i)]) : plain);
                corners[i] = points[m.mesh.triangles[t][i]];
            }
            const bool marked = !options.highlight.empty() && named(m.names[m.face[t]], objects[k].name, options.highlight);
            canvas.triangle(corners, light, marked ? kMarked : kBodies[k % kBodies.size()], first_face[k] + static_cast<int>(m.face[t]));
        }
        for (Vec3 &n : flat) n = unit(n);
        lines.push_back(outlines(objects[k], flat, out.back));
    }
    const std::vector<std::int32_t> faces = canvas.face; // lines are not counted as faces

    const double slack = 1e-3 * std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    for (const bool hidden : {true, false}) { // the visible ones on top
        if (hidden && !options.hidden) continue;
        for (std::size_t k = 0; k < objects.size(); ++k)
            for (const auto &[a, b] : lines[k])
                canvas.line(projected[k][a], projected[k][b], (hidden ? 0.5 : 0.8) * kFine, hidden ? kFaint : kInk, hidden ? Canvas::Style::Hidden : Canvas::Style::Visible, slack);
    }

    std::vector<Note> notes;
    const auto axis = [](int i) { return Vec3{i == 0 ? 1.0 : 0, i == 1 ? 1.0 : 0, i == 2 ? 1.0 : 0}; };
    if (measured) {
        const std::array<std::array<double, 2>, 3> ends{{{low.x, high.x}, {low.y, high.y}, {low.z, high.z}}};
        for (int i = 0; i < 3; ++i) {
            const Vec3 along = axis(i);
            const double ax = dot(along, out.right), ay = -dot(along, out.up), seen = std::hypot(ax, ay);
            const double size = ends[static_cast<std::size_t>(i)][1] - ends[static_cast<std::size_t>(i)][0];
            if (seen < 0.3 || size <= 0) continue; // it points at the viewer
            // Of the four sides of the surrounding box that run this way, the lowest, or for upright ones the leftmost.
            const bool upright = std::abs(ay) > 0.9 * seen;
            Point from, to;
            double best = -1e300;
            for (int side = 0; side < 4; ++side) {
                std::array<double, 3> p{};
                p[static_cast<std::size_t>((i + 1) % 3)] = ends[static_cast<std::size_t>((i + 1) % 3)][side & 1];
                p[static_cast<std::size_t>((i + 2) % 3)] = ends[static_cast<std::size_t>((i + 2) % 3)][side >> 1];
                p[static_cast<std::size_t>(i)] = ends[static_cast<std::size_t>(i)][0];
                const Point a = project({p[0], p[1], p[2]});
                p[static_cast<std::size_t>(i)] = ends[static_cast<std::size_t>(i)][1];
                const Point b = project({p[0], p[1], p[2]});
                const double value = upright ? -(a.x + b.x) : a.y + b.y;
                if (value > best + 1e-6) best = value, from = a, to = b;
            }
            double nx = -ay / seen, ny = ax / seen; // at a right angle, away from the part
            if (upright ? nx > 0 : ny < 0) nx = -nx, ny = -ny;
            const double away = 26 * kFine, past = 32 * kFine, start = 5 * kFine;
            const Point a{from.x + nx * away, from.y + ny * away, 0}, b{to.x + nx * away, to.y + ny * away, 0};
            canvas.line(a, b, 0.6 * kFine, kMeasure, Canvas::Style::Always);
            for (const Point &p : {from, to}) canvas.line({p.x + nx * start, p.y + ny * start, 0}, {p.x + nx * past, p.y + ny * past, 0}, 0.5 * kFine, kMeasure, Canvas::Style::Always);
            canvas.dot(a.x, a.y, 2.5 * kFine, kMeasure), canvas.dot(b.x, b.y, 2.5 * kFine, kMeasure);
            out.sizes.push_back(format(std::round(size * 1000) / 1000) + " mm");
            const double aside = upright ? std::max(0.0, text_width(out.sizes.back()) / 2.0 - 20) : 0; // so that the text doesn't touch the part
            notes.push_back({(a.x + b.x) / 2 / kFine - aside, (a.y + b.y) / 2 / kFine, out.sizes.back(), kMeasure});
        }
    }
    if (options.axes) { // which way is which
        const double x = 40 * kFine, y = canvas.height - 40.0 * kFine;
        const std::array<Colour, 3> colours{{{200, 40, 40}, {20, 140, 50}, {40, 80, 210}}};
        for (int i = 0; i < 3; ++i) {
            const double ax = dot(axis(i), out.right), ay = -dot(axis(i), out.up);
            if (std::hypot(ax, ay) < 0.1) continue;
            canvas.line({x, y, 0}, {x + ax * 22 * kFine, y + ay * 22 * kFine, 0}, 0.9 * kFine, colours[static_cast<std::size_t>(i)], Canvas::Style::Always);
            notes.push_back({(x + ax * 32 * kFine) / kFine, (y + ay * 32 * kFine) / kFine, std::string(1, static_cast<char>('x' + i)), colours[static_cast<std::size_t>(i)]});
        }
    }

    Picture &picture = out.picture;
    picture.width = options.width, picture.height = options.height;
    picture.rgb.resize(static_cast<std::size_t>(options.width) * static_cast<std::size_t>(options.height) * 3);
    out.seen.resize(picture.rgb.size() / 3);
    for (int y = 0; y < options.height; ++y)
        for (int x = 0; x < options.width; ++x) {
            Colour sum{};
            for (int j = 0; j < kFine; ++j)
                for (int i = 0; i < kFine; ++i)
                    for (std::size_t n = 0; n < 3; ++n) sum[n] += canvas.colour[canvas.at(x * kFine + i, y * kFine + j)][n];
            const std::size_t k = static_cast<std::size_t>(y) * static_cast<std::size_t>(options.width) + static_cast<std::size_t>(x);
            for (std::size_t n = 0; n < 3; ++n) picture.rgb[k * 3 + n] = static_cast<std::uint8_t>(std::clamp(sum[n] / (kFine * kFine), 0.0, 255.0));
            out.seen[k] = faces[canvas.at(x * kFine + kFine / 2, y * kFine + kFine / 2)];
        }

    std::vector<Box> taken;
    for (const Note &n : notes) taken.push_back(write(picture, static_cast<int>(n.x), static_cast<int>(n.y), n.text, n.ink, kPaper, false));

    if (options.labels) {
        // For every pixel, how far it is to the end of its face. The number goes where there is most room.
        const int w = options.width, h = options.height;
        const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x); };
        std::vector<int> space(out.seen.size());
        for (const bool forward : {true, false})
            for (int n = 0; n < w * h; ++n) {
                const int x = forward ? n % w : w - 1 - n % w, y = forward ? n / w : h - 1 - n / w, d = forward ? -1 : 1;
                const std::size_t i = index(x, y);
                const auto beside = [&](int px, int py) { return px < 0 || py < 0 || px >= w || py >= h || out.seen[index(px, py)] != out.seen[i] ? 0 : space[index(px, py)] + 1; };
                const int here = std::min(beside(x + d, y), beside(x, y + d));
                space[i] = forward ? here : std::min(space[i], here);
            }
        struct Place {
            long long pixels = 0;
            double x = 0, y = 0;
            int most = 0;
        };
        std::map<std::int32_t, Place> places;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (const std::int32_t f = out.seen[index(x, y)]; f >= 0) {
                    Place &p = places[f];
                    ++p.pixels, p.x += x, p.y += y, p.most = std::max(p.most, space[index(x, y)]);
                }
        std::map<std::int32_t, std::array<int, 2>> spots;
        std::map<std::int32_t, double> nearest;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const std::int32_t f = out.seen[index(x, y)];
                if (f < 0) continue;
                const Place &p = places[f];
                if (p.pixels < 12 || space[index(x, y)] * 10 < p.most * 8) continue;
                const double far = std::hypot(x - p.x / static_cast<double>(p.pixels), y - p.y / static_cast<double>(p.pixels));
                if (const auto known_spot = nearest.find(f); known_spot == nearest.end() || far < known_spot->second) nearest[f] = far, spots[f] = {x, y};
            }
        const auto pixel = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= w || y >= h) return;
            for (std::size_t n = 0; n < 3; ++n) picture.rgb[index(x, y) * 3 + n] = static_cast<std::uint8_t>(kInk[n]);
        };
        for (const auto &[f, spot] : spots) {
            Tag tag = out.faces[static_cast<std::size_t>(f)];
            tag.number = static_cast<int>(out.tags.size()) + 1;
            const std::string text = std::to_string(tag.number);
            const int halfw = text_width(text) / 2 + 5, halfh = 12;
            const auto field = [&](int x, int y) { return Box{x - halfw, y - halfh, x + halfw, y + halfh}; };
            const auto free = [&](int x, int y) {
                const Box b = field(x, y);
                return b.left >= 0 && b.top >= 0 && b.right <= w && b.bottom <= h && std::none_of(taken.begin(), taken.end(), [&](const Box &o) { return b.meets(o); });
            };
            int x = spot[0], y = spot[1];
            if (places[f].most < halfh || !free(x, y)) { // too small for the number, so it goes beside the face, with a line
                bool found = false;
                for (int distance = 26; distance <= 130 && !found; distance += 13)
                    for (const auto &[dx, dy] : {std::array<int, 2>{1, -1}, {-1, -1}, {1, 1}, {-1, 1}, {0, -1}, {1, 0}, {-1, 0}, {0, 1}})
                        if (!found && free(spot[0] + dx * distance, spot[1] + dy * distance)) x = spot[0] + dx * distance, y = spot[1] + dy * distance, found = true;
                const int steps = std::max({std::abs(x - spot[0]), std::abs(y - spot[1]), 1});
                for (int i = 0; i <= steps; ++i) pixel(spot[0] + (x - spot[0]) * i / steps, spot[1] + (y - spot[1]) * i / steps);
                for (int j = -2; j <= 2; ++j)
                    for (int i = -2; i <= 2; ++i) pixel(spot[0] + i, spot[1] + j);
            }
            write(picture, x, y, text, kInk, {255, 246, 190}, true);
            taken.push_back(field(x, y));
            out.tags.push_back(std::move(tag));
        }
    }
    return out;
}

} // namespace cad::render
