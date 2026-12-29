// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Chooses how fine the triangles must be: at most half a pixel away from the real surface.
#include "scene.hpp"

#include "error.hpp"

#include <algorithm>
#include <cmath>

namespace cad {

std::vector<render::Object> scene(const Document &document, int pixels, const std::string &body, double angle) {
    std::vector<render::Object> out;
    std::vector<std::string> names;
    for (const Body &b : document.bodies()) {
        names.push_back(b.name);
        if (!body.empty() && b.name != body) continue;
        const geometry::Measures m = geometry::measure(b.shape);
        const double size = std::hypot(m.high.x - m.low.x, m.high.y - m.low.y, m.high.z - m.low.z);
        const geometry::MeshQuality quality{std::clamp(size / std::max(pixels, 100) / 2, 0.0001, 100.0), angle}; // half a pixel
        out.push_back({b.name, std::make_shared<const geometry::MeshResult>(geometry::make_mesh(b.shape, quality)), m.low, m.high, true});
    }
    for (const Feature &f : document.features) {
        if (!f.imported || !f.imported->mesh) continue;
        names.push_back(f.name);
        if (!body.empty() && f.name != body) continue;
        geometry::MeshResult mesh;
        mesh.mesh = *f.imported->mesh;
        mesh.names = {f.name};
        mesh.face.assign(mesh.mesh.triangles.size(), 0);
        const geometry::MeshMeasures m = geometry::measure(mesh.mesh);
        out.push_back({f.name, std::make_shared<const geometry::MeshResult>(std::move(mesh)), m.low, m.high, false});
    }
    if (out.empty() && !body.empty() && !names.empty()) throw Error("There is no body called \"" + body + "\"." + did_you_mean(body, names));
    if (out.empty()) throw Error("There is nothing to draw yet. A picture needs at least one body.");
    return out;
}

std::string thumbnail(const Document &document) {
    try {
        render::Options options;
        options.width = options.height = 256, options.axes = false;
        // Half a pixel is accurate enough at this size. Fine steps around every small hole would take most of the time for saving.
        constexpr double steps = 0.8;
        return render::png(render::draw(scene(document, options.width, "", steps), options).picture);
    } catch (const Error &) {
        return {}; // a missing picture must never prevent saving
    }
}

} // namespace cad
