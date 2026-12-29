// SPDX-License-Identifier: LGPL-2.1-or-later
// Which OCCT operations stop when asked to? Runs each one in full, then again with a cancel request after a fifth of that
// time, and measures how long it takes to come back. The numbers inform the design; there is nothing to pass or fail,
// except that a cancelled operation must not crash or claim to be finished.
#include "perf.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Message_ProgressIndicator.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace {

double now_ms() { return static_cast<double>(cad::perf::now_ns()) / 1e6; }

class Deadline : public Message_ProgressIndicator {
public:
    explicit Deadline(double at) : at_(at) {}
    std::atomic<bool> asked{false}; // the operation checked at least once after the deadline
    bool UserBreak() override {
        if (now_ms() < at_) return false;
        asked = true;
        return true;
    }
    void Show(const Message_ProgressScope &, const bool) override {}

private:
    double at_;
};

// The operation returns true if it says that it finished properly.
using Operation = std::function<bool(const Message_ProgressRange &)>;

int problems = 0;

void test(const char *name, const Operation &run) {
    double start = now_ms();
    const bool finished = run(Message_ProgressRange());
    const double full = now_ms() - start;
    Handle(Deadline) deadline = new Deadline(now_ms() + full / 5);
    start = now_ms();
    bool claims_done = false;
    try {
        claims_done = run(deadline->Start());
    } catch (const Standard_Failure &) { // an acceptable way to stop
    }
    const double cancelled = now_ms() - start, delay = cancelled - full / 5;
    const char *verdict = !deadline->asked ? "never checks" : cancelled < full * 0.6 ? "stops" : "checks, but late";
    std::printf("%-34s %8.0f ms %12.0f ms   %-18s%s\n", name, full, delay, verdict,
                !finished ? " DID NOT FINISH NORMALLY" : claims_done && deadline->asked && cancelled < full * 0.6 ? " CLAIMS TO BE DONE" : "");
    problems += !finished;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const TopoDS_Shape plate = BRepPrimAPI_MakeBox(400, 400, 20).Shape();
    NCollection_List<TopoDS_Shape> plates, holes;
    plates.Append(plate);
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 12; ++j)
            holes.Append(BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(20 + 30 * i, 20 + 30 * j, -1), gp::DZ()), 4, 22).Shape());
    const auto cut = [&](const Message_ProgressRange &range) {
        BRepAlgoAPI_Cut op;
        op.SetArguments(plates);
        op.SetTools(holes);
        op.Build(range);
        return op.IsDone() && !op.HasErrors();
    };
    BRepAlgoAPI_Cut drilled;
    drilled.SetArguments(plates);
    drilled.SetTools(holes);
    drilled.Build();
    const TopoDS_Shape part = drilled.Shape();

    std::printf("%-34s %11s %15s   %s\n", "Operation", "full time", "delay to stop", "result");
    test("boolean: 144 holes at once", cut);
    test("meshing, one thread", [&](const Message_ProgressRange &range) {
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(part, true, false).Shape();
        IMeshTools_Parameters settings;
        settings.Deflection = 0.001;
        settings.Angle = 0.1;
        BRepMesh_IncrementalMesh mesh(copy, settings, range);
        return mesh.IsDone() && mesh.GetStatusFlags() == 0;
    });
    test("fillet: 144 hole edges", [&](const Message_ProgressRange &range) {
        BRepFilletAPI_MakeFillet op(part);
        int added = 0;
        for (TopExp_Explorer face(part, TopAbs_FACE); face.More() && added < 144; face.Next())
            for (TopExp_Explorer e(face.Current(), TopAbs_EDGE); e.More(); e.Next())
                if (op.Contour(TopoDS::Edge(e.Current())) == 0 && face.Current().Orientation() == TopAbs_REVERSED) {
                    op.Add(0.5, TopoDS::Edge(e.Current()));
                    ++added;
                    break;
                }
        op.Build(range);
        return op.IsDone();
    });
    test("shell of the drilled plate", [&](const Message_ProgressRange &range) {
        BRepOffsetAPI_MakeThickSolid op;
        op.MakeThickSolidByJoin(part, NCollection_List<TopoDS_Shape>(), 0.5, 1e-3, BRepOffset_Skin, false, false, GeomAbs_Arc, false, range);
        return op.IsDone();
    });
    const std::string step = (std::filesystem::temp_directory_path() / "cad_cancel.step").string();
    test("STEP: convert the model", [&](const Message_ProgressRange &range) {
        STEPControl_Writer writer;
        const bool ok = writer.Transfer(part, STEPControl_AsIs, true, range) == IFSelect_RetDone;
        return ok;
    });
    STEPControl_Writer writer;
    writer.Transfer(part, STEPControl_AsIs);
    writer.Write(step.c_str());
    test("STEP: read the file", [&](const Message_ProgressRange &) {
        STEPControl_Reader reader; // this part offers no way to cancel
        return reader.ReadFile(step.c_str()) == IFSelect_RetDone;
    });
    test("STEP: convert into a shape", [&](const Message_ProgressRange &range) {
        STEPControl_Reader reader;
        reader.ReadFile(step.c_str());
        return reader.TransferRoots(range) > 0;
    });
    std::filesystem::remove(step);
    std::printf("\n%s\n", problems ? "FAILED" : "PASSED");
    return problems;
}
