// SPDX-License-Identifier: LGPL-2.1-or-later
//
// What each feature costs, for the heatmap in the window. The times are noted by rebuild(); memory is worked out here, only when somebody
// asks for it. Declared in document.hpp.
#include "document.hpp"

#include <map>

namespace cad {

std::string feature_of(const std::string &face) { return face.substr(0, face.find_first_of("./")); }

std::vector<FeatureCost> feature_costs(const Document &document) {
    std::vector<geometry::Shape> shapes;
    for (const Feature &f : document.features) shapes.push_back(f.imported && f.imported->shape ? f.imported->shape : f.body);
    const std::vector<std::size_t> bytes = geometry::own_memory(shapes);
    std::vector<FeatureCost> out;
    for (std::size_t i = 0; i < document.features.size(); ++i) {
        const Feature &f = document.features[i];
        FeatureCost cost{f.name, f.type, static_cast<double>(f.took) / 1e6, bytes[i]};
        if (f.asset) cost.bytes += f.asset->content.size();
        if (f.imported && f.imported->mesh) cost.bytes += f.imported->mesh->points.size() * sizeof(Vec3) + f.imported->mesh->triangles.size() * 12;
        out.push_back(std::move(cost));
    }
    // Holes that were cut together have only one body, after the last of them, and so have all steps of a part that was just opened. They
    // share its memory by the number of their faces in it.
    std::map<std::string, std::vector<std::size_t>> waiting; // for every body, the steps without one of their own
    for (std::size_t i = 0; i < document.features.size(); ++i) {
        const Feature &f = document.features[i];
        std::vector<std::size_t> &before = waiting[f.target];
        if (f.combined) {
            before.push_back(i);
            continue;
        }
        if (!f.body) continue;
        std::map<std::string, std::size_t> faces;
        if (!before.empty())
            for (const std::string &face : geometry::face_names(f.body)) ++faces[feature_of(face)];
        std::size_t all = faces[f.name];
        for (const std::size_t b : before) all += faces[document.features[b].name];
        const std::size_t shared = bytes[i];
        for (const std::size_t b : before) {
            const std::size_t part = all ? shared * faces[document.features[b].name] / all : 0;
            out[b].bytes += part, out[i].bytes -= part;
        }
        before.clear();
    }
    return out;
}

void calculate_again(Document &document) {
    for (Feature &f : document.features) f.key.clear(), f.took = 0;
    rebuild(document);
}

} // namespace cad
