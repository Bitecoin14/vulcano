// SPDX-License-Identifier: LGPL-2.1-or-later
// Only for S3 (size and start-up time). Uses one entry point of every library part that version 1.0 needs, so that the
// linker includes them. It is only run with --everything, which also shows that they work together in one program.
#include <ASMTAssembly.h>
#include <GCS.h>

#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GProp_GProps.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <IGESControl_Reader.hxx>
#include <IGESControl_Writer.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPControl_Reader.hxx>
#include <ShapeFix_Shape.hxx>
#include <StlAPI_Writer.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <cmath>
#include <cstdio>
#include <filesystem>

int use_everything() {
    const std::string folder = std::filesystem::temp_directory_path().string();
    const std::string step = folder + "/cad_s3.step", iges = folder + "/cad_s3.igs", stl = folder + "/cad_s3.stl";
    int problems = 0;
    const auto check = [&](bool ok, const char *what) {
        std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
        problems += !ok;
    };
    const auto volume = [](const TopoDS_Shape &s) {
        GProp_GProps p;
        BRepGProp::VolumeProperties(s, p);
        return p.Mass();
    };

    const TopoDS_Shape box = BRepPrimAPI_MakeBox(100, 60, 40).Shape();
    BRepFilletAPI_MakeFillet fillet(box);
    fillet.Add(5, TopoDS::Edge(TopExp_Explorer(box, TopAbs_EDGE).Current()));
    BRepFilletAPI_MakeChamfer chamfer(box);
    chamfer.Add(5, TopoDS::Edge(TopExp_Explorer(box, TopAbs_EDGE).Current()));
    NCollection_List<TopoDS_Shape> open;
    open.Append(TopExp_Explorer(box, TopAbs_FACE).Current());
    BRepOffsetAPI_MakeThickSolid shell;
    shell.MakeThickSolidByJoin(box, open, -2, 1e-3);
    check(volume(fillet.Shape()) < 240000 && volume(chamfer.Shape()) < volume(fillet.Shape()) && volume(shell.Shape()) < 60000,
          "fillet, chamfer and shell");

    const auto square = [](double size, double z) {
        BRepBuilderAPI_MakeWire wire;
        const gp_Pnt p[4] = {{0, 0, z}, {size, 0, z}, {size, size, z}, {0, size, z}};
        for (int i = 0; i < 4; ++i) wire.Add(BRepBuilderAPI_MakeEdge(p[i], p[(i + 1) % 4]).Edge());
        return wire.Wire();
    };
    BRepOffsetAPI_ThruSections loft(true, true);
    loft.AddWire(square(20, 0));
    loft.AddWire(square(10, 30));
    const TopoDS_Wire path = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Pnt(0, 0, 0), gp_Pnt(0, 0, 50)).Edge()).Wire();
    const TopoDS_Shape sweep = BRepOffsetAPI_MakePipe(path, BRepBuilderAPI_MakeFace(square(10, 0)).Face()).Shape();
    const TopoDS_Shape turned = BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(square(10, 0)).Face(), gp::OY()).Shape();
    // Frustum volume: h/3 * (A1 + A2 + sqrt(A1*A2)) = 7000. Cylinder: pi * r^2 * h.
    check(std::abs(volume(loft.Shape()) - 7000) < 1e-6 && std::abs(volume(sweep) - 5000) < 1e-6 &&
              std::abs(volume(turned) - 1000 * M_PI) < 1e-6, "loft, sweep and revolve");

    Handle(TDocStd_Document) document = new TDocStd_Document("BinXCAF");
    XCAFDoc_DocumentTool::ShapeTool(document->Main())->AddShape(box);
    STEPCAFControl_Writer writer;
    writer.Transfer(document);
    check(writer.Write(step.c_str()) == IFSelect_RetDone, "write STEP");
    Handle(TDocStd_Document) loaded = new TDocStd_Document("BinXCAF");
    STEPCAFControl_Reader reader;
    check(reader.ReadFile(step.c_str()) == IFSelect_RetDone && reader.Transfer(loaded), "read STEP with structure");
    STEPControl_Reader plain;
    plain.ReadFile(step.c_str());
    plain.TransferRoots();
    check(std::abs(volume(plain.OneShape()) - 240000) < 1e-3, "STEP keeps the volume");
    IGESControl_Writer iges_writer("MM", 1);
    iges_writer.AddShape(box);
    check(iges_writer.Write(iges.c_str()), "write IGES");
    IGESControl_Reader iges_reader;
    check(iges_reader.ReadFile(iges.c_str()) == IFSelect_RetDone, "read IGES");
    BRepMesh_IncrementalMesh(box, 0.1);
    check(StlAPI_Writer().Write(box, stl.c_str()), "write STL");
    ShapeFix_Shape fix(box);
    fix.Perform();
    check(BRepCheck_Analyzer(fix.Shape()).IsValid(), "repair and validity check");

    Handle(HLRBRep_Algo) drawing = new HLRBRep_Algo();
    drawing->Add(box);
    drawing->Projector(HLRAlgo_Projector(gp_Ax2(gp::Origin(), gp::DZ())));
    drawing->Update();
    drawing->Hide();
    check(!HLRBRep_HLRToShape(drawing).VCompound().IsNull(), "drawing view");

    GCS::System sketch;
    double x = 3, target = 7;
    sketch.addConstraintEqual(&x, &target, 1);
    GCS::VEC_pD unknowns{&x};
    sketch.declareUnknowns(unknowns);
    sketch.initSolution();
    sketch.solve();
    sketch.applySolution();
    check(std::abs(x - 7) < 1e-9 && MbD::ASMTAssembly::With() != nullptr, "sketch and assembly solvers");
    for (const std::string &file : {step, iges, stl}) std::filesystem::remove(file);
    std::printf("%s\n", problems ? "FAILED" : "Everything works together in one program");
    return problems ? 1 : 0;
}
