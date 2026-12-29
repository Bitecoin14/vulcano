// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Export: writes the file under a temporary name, reads it back with the kernel, and compares everything that can be measured.
// Import: collects all solids, closes loose surfaces if they fit together, repairs small faults, and names the faces. Only one of
// them runs at a time.
#include "step.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <sstream>

#include <APIHeaderSection_MakeHeader.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Interface_InterfaceModel.hxx>
#include <Interface_Static.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <STEPControl_Controller.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <StepBasic_Product.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <StepData_StepModel.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <XSControl_TransferReader.hxx>
#include <XSControl_WorkSession.hxx>

namespace cad::io {
namespace {

std::string utf8(const std::filesystem::path &path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

// STEP files are plain ASCII. ISO 10303-21 writes other characters as \X2\00E9\X0\ or, beyond 16 bits, \X4\0001F529\X0\.
std::string encode(const std::string &text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const std::size_t length = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;
        if (length == 0 || i + length > text.size()) throw Error("The part data contains text that is not valid UTF-8.");
        std::uint32_t code = length == 1 ? c : c & (0xFFu >> (length + 1));
        for (std::size_t k = 1; k < length; ++k) code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        i += length;
        // The backslash gets a code as well: OCCT's writer doubles some of them and not others.
        if (code >= 0x20 && code < 0x7F && code != '\\') out += static_cast<char>(code);
        else {
            char hex[24];
            std::snprintf(hex, sizeof hex, code > 0xFFFF ? R"(\X4\%08X\X0\)" : R"(\X2\%04X\X0\)", static_cast<unsigned>(code));
            out += hex;
        }
    }
    return out;
}

Handle(TCollection_HAsciiString) ascii(const std::string &encoded) { return new TCollection_HAsciiString(encoded.c_str()); }

StepInfo encoded(const StepInfo &info) {
    return {encode(info.number), encode(info.title.empty() ? info.number : info.title), encode(info.revision), encode(info.author)};
}

// OCCT fills in its own names, and adds a counter to the part number.
void describe(STEPControl_Writer &writer, const StepInfo &info, const std::string &file) {
    const Handle(StepData_StepModel) model = writer.Model();
    for (int i = 1; i <= model->NbEntities(); ++i) {
        const Handle(Standard_Transient) entity = model->Value(i);
        if (const auto product = Handle(StepBasic_Product)::DownCast(entity); !product.IsNull()) {
            product->SetId(ascii(info.number));
            product->SetName(ascii(info.title));
        }
        if (const auto version = Handle(StepBasic_ProductDefinitionFormation)::DownCast(entity); !version.IsNull()) version->SetId(ascii(info.revision));
    }
    APIHeaderSection_MakeHeader header(model);
    header.SetName(ascii(encode(file)));
    header.SetAuthorValue(1, ascii(info.author));
    header.SetOrganizationValue(1, ascii(""));
    header.SetOriginatingSystem(ascii("Vulcano 0.0"));
    header.SetAuthorisation(ascii(""));
    header.SetDescriptionValue(1, ascii(info.title));
}

StepInfo described(const STEPControl_Reader &reader) {
    StepInfo info;
    const auto text = [](const Handle(TCollection_HAsciiString) &s) { return s.IsNull() ? std::string() : std::string(s->ToCString()); };
    const Handle(Interface_InterfaceModel) model = reader.WS()->Model();
    for (int i = 1; i <= model->NbEntities(); ++i) {
        const Handle(Standard_Transient) entity = model->Value(i);
        if (const auto product = Handle(StepBasic_Product)::DownCast(entity); !product.IsNull()) info.number = text(product->Id()), info.title = text(product->Name());
        if (const auto version = Handle(StepBasic_ProductDefinitionFormation)::DownCast(entity); !version.IsNull()) info.revision = text(version->Id());
    }
    return info;
}

bool close(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }
bool close(const Vec3 &a, const Vec3 &b, double tolerance) { return close(a.x, b.x, tolerance) && close(a.y, b.y, tolerance) && close(a.z, b.z, tolerance); }

std::mutex one_at_a_time; // OCCT keeps its settings for STEP in global variables

} // namespace

StepReport export_step(const geometry::Shape &shape, const std::filesystem::path &path, const StepInfo &plain_info) {
    if (!shape) throw Error("There is no geometry to export.");
    const StepInfo info = encoded(plain_info);
    perf::Zone zone(perf::Subsystem::ImportExport);
    const std::lock_guard lock(one_at_a_time);
    std::filesystem::path next = path;
    next += ".new";
    const auto fail = [&](const std::string &why) {
        std::error_code ignored;
        std::filesystem::remove(next, ignored);
        throw Error("The STEP file was not written: " + why);
    };
    try {
        Message::DefaultMessenger()->ChangePrinters().Clear(); // OCCT would print its own statistics
        STEPControl_Controller::Init();
        if (!Interface_Static::SetCVal("write.step.schema", "AP242DIS") || !Interface_Static::SetCVal("write.step.unit", "MM")) fail("the export settings were refused.");
        STEPControl_Writer writer;
        if (writer.Transfer(shape.get().shape, STEPControl_AsIs) != IFSelect_RetDone) fail("the model could not be converted.");
        describe(writer, info, utf8(path.filename()));
        if (writer.Write(utf8(next).c_str()) != IFSelect_RetDone) fail("the file could not be saved.");

        STEPControl_Reader reader;
        if (reader.ReadFile(utf8(next).c_str()) != IFSelect_RetDone || reader.TransferRoots() < 1) fail("the finished file could not be read back.");
        StepReport report;
        report.info = described(reader);
        report.read_back = geometry::measure(geometry::Shape(naming::NamedShape{reader.OneShape(), {}}));
        const StepInfo plain{plain_info.number, plain_info.title.empty() ? plain_info.number : plain_info.title, plain_info.revision, {}};
        const auto same = [&](std::string StepInfo::*field) { return report.info.*field == plain.*field || report.info.*field == info.*field; }; // decoded or not
        if (!same(&StepInfo::number) || !same(&StepInfo::title) || !same(&StepInfo::revision)) fail("the part number, title or revision changed when read back.");
        const geometry::Measures a = geometry::measure(shape), &b = report.read_back;
        if (a.solids != b.solids || a.faces != b.faces) fail("reading it back gave " + std::to_string(b.faces) + " faces instead of " + std::to_string(a.faces) + ".");
        if (!close(a.volume, b.volume, 1e-6 * a.volume) || !close(a.area, b.area, 1e-6 * a.area)) fail("reading it back gave a volume of " + format(b.volume) + " mm3 instead of " + format(a.volume) + " mm3.");
        const double tolerance = 1e-6 + 1e-6 * std::max({a.high.x - a.low.x, a.high.y - a.low.y, a.high.z - a.low.z});
        if (!close(a.low, b.low, tolerance) || !close(a.high, b.high, tolerance) || !close(a.centre, b.centre, tolerance)) fail("reading it back gave a different size or position.");
        report.bytes = std::filesystem::file_size(next);
        std::filesystem::rename(next, path);
        return report;
    } catch (const Standard_Failure &failure) {
        fail(failure.what());
    } catch (const std::filesystem::filesystem_error &error) {
        fail(error.what());
    }
    return {}; // never reached
}

bool looks_like_step(const std::string &content) { return content.substr(0, 1000).find("ISO-10303-21") != std::string::npos; }

geometry::Shape read_step(const std::string &content, const std::string &name, std::vector<std::string> &notes) {
    perf::Zone zone(perf::Subsystem::ImportExport);
    const std::lock_guard lock(one_at_a_time);
    return geometry::guarded("Reading the STEP file", [&] {
        Message::DefaultMessenger()->ChangePrinters().Clear();
        STEPControl_Controller::Init();
        if (!Interface_Static::SetCVal("xstep.cascade.unit", "MM")) throw Error("The kernel refused the import settings.");
        STEPControl_Reader reader;
        std::istringstream in(content);
        if (reader.ReadStream("import", in) != IFSelect_RetDone) throw Error("The STEP file is damaged, so it could not be read.");
        if (reader.TransferRoots() < 1) throw Error("The STEP file contains no geometry.");
        const TopoDS_Shape all = reader.OneShape();
        if (all.IsNull()) throw Error("The STEP file contains no geometry.");

        naming::NamedShape out;
        TopoDS_Compound solids;
        BRep_Builder().MakeCompound(solids);
        int count = 0, loose = 0;
        const auto add = [&](TopoDS_Shape solid) {
            GProp_GProps p;
            BRepGProp::VolumeProperties(solid, p);
            if (p.Mass() < 0) solid.Reverse();
            if (++count == 1) out.shape = solid;
            BRep_Builder().Add(solids, solid);
        };
        for (TopExp_Explorer it(all, TopAbs_SOLID); it.More(); it.Next()) add(it.Current());
        // Some programs write only the surfaces of a solid.
        ShapeList surfaces;
        for (TopExp_Explorer it(all, TopAbs_FACE, TopAbs_SOLID); it.More(); it.Next()) surfaces.Append(it.Current());
        if (!surfaces.IsEmpty()) {
            BRepBuilderAPI_Sewing sewing(1e-3);
            for (const TopoDS_Shape &face : surfaces) sewing.Add(face);
            sewing.Perform();
            int closed = 0;
            for (TopExp_Explorer it(sewing.SewedShape(), TopAbs_SHELL); it.More(); it.Next()) {
                if (!BRep_Tool::IsClosed(it.Current())) continue;
                add(BRepBuilderAPI_MakeSolid(TopoDS::Shell(it.Current())).Solid()), ++closed;
                for (TopExp_Explorer f(it.Current(), TopAbs_FACE); f.More(); f.Next()) --loose;
            }
            loose += surfaces.Extent();
            if (closed) notes.push_back(std::to_string(closed) + (closed == 1 ? " closed surface was" : " closed surfaces were") + " turned into a solid.");
        }
        if (count == 0) throw Error("The STEP file contains no solid, only surfaces or lines that don't enclose a volume.");
        if (loose > 0) notes.push_back(std::to_string(loose) + (loose == 1 ? " surface that belongs" : " surfaces that belong") + " to no solid " + (loose == 1 ? "was" : "were") + " left out.");
        if (count > 1) out.shape = solids;

        if (!BRepCheck_Analyzer(out.shape).IsValid()) {
            const Handle(ShapeFix_Shape) fix = new ShapeFix_Shape(out.shape);
            fix->Perform();
            if (!fix->Shape().IsNull() && BRepCheck_Analyzer(fix->Shape()).IsValid()) out.shape = fix->Shape(), notes.push_back("The geometry had faults, which were repaired.");
            else notes.push_back("The geometry has faults that could not be repaired. Features built on it may fail.");
        }

        ShapeMap faces;
        TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
        const Handle(StepData_StepModel) model = reader.StepModel();
        std::map<int, int> used;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const Handle(Standard_Transient) entity = reader.WS()->TransferReader()->EntityFromShapeResult(faces(i), 1);
            const int number = entity.IsNull() ? 0 : model->IdentLabel(entity);
            std::string text = name + (number > 0 ? "/face" + std::to_string(number) : "/surface" + std::to_string(i));
            if (number > 0 && ++used[number] > 1) text += "_" + std::to_string(used[number]); // a part that is used several times
            out.names.emplace(faces(i), text);
        }
        return geometry::Shape(std::move(out));
    });
}

} // namespace cad::io
