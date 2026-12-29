// SPDX-License-Identifier: LGPL-2.1-or-later
// Finished shapes as bytes, so that a part opens without calculating everything again.
#include "error.hpp"
#include "geometry.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"

#include <sstream>

#include <BinTools.hxx>
#include <Standard_Version.hxx>
#include <TopExp.hxx>

namespace cad::geometry {

std::string kernel_version() { return OCC_VERSION_COMPLETE; }

Stored store(const Shape &shape) {
    return guarded("Storing the shape", [&] {
        const naming::NamedShape &model = shape.get();
        std::ostringstream out(std::ios::binary);
        BinTools::Write(model.shape, out, false, false, BinTools_FormatVersion_CURRENT);
        Stored stored{out.str(), {}};
        ShapeMap faces;
        TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const auto it = model.names.find(faces(i));
            stored.names.push_back(it == model.names.end() ? "" : it->second);
        }
        return stored;
    });
}

Shape restore(const Stored &stored) {
    return guarded("Reading the stored shape", [&] {
        std::istringstream in(stored.bytes, std::ios::binary);
        naming::NamedShape out;
        BinTools::Read(out.shape, in);
        if (out.shape.IsNull()) throw Error("The stored shape is damaged.");
        ShapeMap faces;
        TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
        if (static_cast<std::size_t>(faces.Extent()) != stored.names.size()) throw Error("The stored shape is damaged.");
        for (int i = 1; i <= faces.Extent(); ++i)
            if (const std::string &name = stored.names[static_cast<std::size_t>(i) - 1]; !name.empty()) out.names.emplace(faces(i), name);
        return Shape(std::move(out));
    });
}

} // namespace cad::geometry
