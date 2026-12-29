// SPDX-License-Identifier: LGPL-2.1-or-later
//
// S2 and S3: a Qt window with OCCT's 3D view inside.
//
//   s2_viewport                 interactive: left mouse rotates, middle moves, wheel zooms, click selects
//   s2_viewport --measure       rotates the model by itself, reports times and exits
//   s2_viewport --start-only    exits after the first picture, to measure start-up
#include "perf.hpp"
#include "occt_types.hpp"

#include <algorithm>
#include <cstdio>
#include <vector>

#include <QApplication>
#include <QScreen>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QMouseEvent>
#include <QStatusBar>
#include <QTimer>
#include <QWheelEvent>

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Poly_Triangulation.hxx>
#include <Prs3d_Drawer.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <Prs3d_LineAspect.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#ifdef _WIN32
#include <WNT_Window.hxx>
#include <windows.h>
#else
#include <Xw_Window.hxx>
#include <fstream>
#include <sstream>
#include <unistd.h>
#endif

using cad::StringPairs;

#ifdef CAD_EVERYTHING
int use_everything(); // see everything.cpp
#endif

namespace {

// Time since the operating system started this process, so loading libraries is included.
double process_age_ms() {
#ifdef _WIN32
    FILETIME created, unused, now;
    GetProcessTimes(GetCurrentProcess(), &created, &unused, &unused, &unused);
    GetSystemTimePreciseAsFileTime(&now);
    const auto ticks = [](const FILETIME &t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double>(ticks(now) - ticks(created)) / 1e4;
#else
    std::ifstream stat("/proc/self/stat"), uptime("/proc/uptime");
    std::string text((std::istreambuf_iterator<char>(stat)), {});
    std::istringstream fields(text.substr(text.rfind(')') + 2));
    std::string field;
    for (int i = 3; i <= 22; ++i) fields >> field; // field 22: start time in clock ticks
    double up = 0;
    uptime >> up;
    return (up - std::stod(field) / static_cast<double>(sysconf(_SC_CLK_TCK))) * 1000;
#endif
}

struct Scene {
    TopoDS_Shape shape;
    std::size_t triangles = 0;
};

// About one million triangles, made of many separate curved parts.
Scene heavy_scene() {
    TopoDS_Compound compound;
    BRep_Builder builder;
    builder.MakeCompound(compound);
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j) {
            const gp_Pnt c(20.0 * i, 20.0 * j, 0);
            builder.Add(compound, BRepAlgoAPI_Cut(BRepPrimAPI_MakeSphere(c, 9).Shape(),
                                                  BRepPrimAPI_MakeBox(gp_Pnt(c.X(), c.Y(), -10), 10, 10, 20).Shape())
                                      .Shape());
        }
    BRepMesh_IncrementalMesh(compound, 0.022, false, 0.5, true);
    Scene scene{compound};
    for (TopExp_Explorer it(compound, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location location;
        const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), location);
        if (!mesh.IsNull()) scene.triangles += static_cast<std::size_t>(mesh->NbTriangles());
    }
    return scene;
}

class Viewport : public QWidget {
public:
    Viewport() {
        setAttribute(Qt::WA_PaintOnScreen);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_NativeWindow);
        setMouseTracking(true);
        setMinimumSize(640, 480);
    }
    QPaintEngine *paintEngine() const override { return nullptr; } // OCCT draws, not Qt

    void start() {
        Handle(Aspect_DisplayConnection) display = new Aspect_DisplayConnection();
        Handle(OpenGl_GraphicDriver) driver = new OpenGl_GraphicDriver(display, false);
        driver->ChangeOptions().swapInterval = 0; // measure the real speed, not the screen's refresh rate
        viewer_ = new V3d_Viewer(driver);
        Handle(V3d_DirectionalLight) lamp = new V3d_DirectionalLight(gp_Dir(0.45, -0.65, -0.6), Quantity_NOC_WHITE);
        lamp->SetHeadlight(true);
        viewer_->AddLight(lamp);
        viewer_->AddLight(new V3d_AmbientLight(Quantity_Color(0.35, 0.35, 0.35, Quantity_TOC_RGB)));
        viewer_->SetLightOn();
        view_ = viewer_->CreateView();
#ifdef _WIN32
        Handle(WNT_Window) window = new WNT_Window(reinterpret_cast<Aspect_Handle>(winId()));
#else
        Handle(Xw_Window) window = new Xw_Window(display, static_cast<Aspect_Drawable>(winId()));
#endif
        view_->SetWindow(window);
        if (!window->IsMapped()) window->Map();
        view_->SetBackgroundColor(Quantity_Color(0.93, 0.94, 0.95, Quantity_TOC_sRGB));
        view_->SetImmediateUpdate(false);
        context_ = new AIS_InteractiveContext(viewer_);
    }
    void show_shape(const TopoDS_Shape &shape) {
        Handle(AIS_Shape) object = new AIS_Shape(shape);
        object->SetColor(Quantity_Color(0.35, 0.55, 0.8, Quantity_TOC_sRGB));
        object->Attributes()->SetAutoTriangulation(false);
        object->Attributes()->SetFaceBoundaryDraw(true); // dark edges, as in a real modelling view
        object->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_NOC_BLACK, Aspect_TOL_SOLID, 1.0));
        // The selection mode must be given here. A shape displayed without one can never be picked, even if a mode is
        // activated later: OCCT 8.0.1 then does not register it for selection.
        context_->Display(object, AIS_Shaded, AIS_Shape::SelectionMode(TopAbs_FACE), false);
        view_->SetProj(V3d_XposYnegZpos);
        view_->FitAll(0.05, false);
    }
    std::string device() const {
        StringPairs info;
        view_->DiagnosticInformation(info, Graphic3d_DiagnosticInfo_Device);
        std::string out;
        for (StringPairs::Iterator it(info); it.More(); it.Next())
            out += std::string(it.Key().ToCString()) + "=" + it.Value().ToCString() + "; ";
        return out;
    }
    double draw_ms() {
        const std::uint64_t start = cad::perf::now_ns();
        {
            cad::perf::Zone zone(cad::perf::Subsystem::Rendering);
            view_->Redraw();
        }
        return static_cast<double>(cad::perf::now_ns() - start) / 1e6;
    }
    void turn(double degrees) { view_->Turn(V3d_Z, degrees * M_PI / 180, true); }
    // Returns the time to find what is under a point, or -1 if nothing is there.
    double pick_ms(int x, int y) {
        const std::uint64_t start = cad::perf::now_ns();
        context_->MoveTo(x, y, view_, false);
        const double ms = static_cast<double>(cad::perf::now_ns() - start) / 1e6;
        return context_->HasDetected() ? ms : -1;
    }

protected:
    void paintEvent(QPaintEvent *) override { if (!view_.IsNull()) view_->InvalidateImmediate(), view_->Redraw(); }
    void resizeEvent(QResizeEvent *) override { if (!view_.IsNull()) view_->MustBeResized(); }
    void mousePressEvent(QMouseEvent *e) override {
        last_ = pixel(e->position());
        if (e->button() == Qt::LeftButton) view_->StartRotation(last_.x(), last_.y());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const QPoint p = pixel(e->position());
        if (e->buttons() & Qt::LeftButton) view_->Rotation(p.x(), p.y());
        else if (e->buttons() & Qt::MiddleButton) view_->Pan(p.x() - last_.x(), last_.y() - p.y());
        else context_->MoveTo(p.x(), p.y(), view_, false);
        last_ = p;
        view_->Redraw();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) context_->SelectDetected(), view_->Redraw();
    }
    void wheelEvent(QWheelEvent *e) override {
        const QPoint p = pixel(e->position());
        view_->StartZoomAtPoint(p.x(), p.y());
        view_->ZoomAtPoint(0, 0, e->angleDelta().y() / 8, 0);
        view_->Redraw();
    }

private:
    QPoint pixel(const QPointF &p) const { return (p * devicePixelRatioF()).toPoint(); }
    Handle(V3d_Viewer) viewer_;
    Handle(V3d_View) view_;
    Handle(AIS_InteractiveContext) context_;
    QPoint last_;
};

double percentile(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(p * static_cast<double>(v.size())))];
}

int measure(Viewport &viewport) {
    const Scene scene = heavy_scene();
    viewport.show_shape(scene.shape);
    std::printf("Device: %s\nView: %dx%d, %zu triangles\n", viewport.device().c_str(),
                static_cast<int>(viewport.width() * viewport.devicePixelRatioF()),
                static_cast<int>(viewport.height() * viewport.devicePixelRatioF()), scene.triangles);
    for (int i = 0; i < 20; ++i) viewport.turn(3), viewport.draw_ms(); // let the graphics card warm up

    std::vector<double> frames;
    const std::uint64_t start = cad::perf::now_ns();
    while (frames.size() < 2000 && cad::perf::now_ns() - start < 8'000'000'000) {
        viewport.turn(1);
        frames.push_back(viewport.draw_ms());
        QCoreApplication::processEvents();
    }
    const double fps = 1000.0 * static_cast<double>(frames.size()) / (static_cast<double>(cad::perf::now_ns() - start) / 1e6);
    viewport.pick_ms(5, 5); // the first pick builds the search structure
    std::vector<double> picks;
    int hits = 0;
    for (int i = 1; i < 20; ++i)
        for (int j = 1; j < 20; ++j) {
            const double ms = viewport.pick_ms(viewport.width() * i / 20, viewport.height() * j / 20);
            if (ms >= 0) ++hits, picks.push_back(ms);
        }
    if (picks.empty()) picks.push_back(1e9);
    std::printf("Rotation: %.0f fps on average, slowest 1%% of pictures take %.1f ms\n", fps, percentile(frames, 0.99));
    std::printf("Selection: %d hits, %.2f ms typical, %.2f ms slowest\n", hits, percentile(picks, 0.5), percentile(picks, 1.0));
    const bool ok = scene.triangles >= 1'000'000 && fps >= 60 && percentile(frames, 0.99) < 1000.0 / 60 && hits > 50 && percentile(picks, 0.99) < 16;
    std::printf("\nS2 %s\n", ok ? "PASSED" : "FAILED");
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
#ifndef _WIN32
    // OCCT's viewer needs an X11 window. Under Wayland that means XWayland.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
#endif
    QApplication app(argc, argv);
    const QStringList args = QApplication::arguments();
#ifdef CAD_EVERYTHING
    if (args.contains("--everything")) return use_everything();
#endif
    QMainWindow window;
    auto *viewport = new Viewport;
    window.setCentralWidget(viewport);
    window.setWindowTitle("CAD viewport prototype");
    window.statusBar()->showMessage("Left: rotate   Middle: move   Wheel: zoom");
    window.resize(1280, 800);
    window.show();
    int code = 0;
    try {
        viewport->start();
        const TopoDS_Shape box = BRepPrimAPI_MakeBox(100, 60, 40).Shape();
        BRepMesh_IncrementalMesh(box, 0.1);
        viewport->show_shape(box);
        viewport->draw_ms();
        QCoreApplication::processEvents();
        viewport->draw_ms();
        std::printf("Start-up: %.0f ms from process start to first picture\n", process_age_ms());
        if (args.contains("--start-only")) return 0;
        if (const auto i = args.indexOf("--picture"); i >= 0 && i + 1 < args.size()) {
            const bool saved = window.screen()->grabWindow(window.winId()).save(args[i + 1]);
            std::printf("Picture of the window %s\n", saved ? "saved" : "could not be saved");
            return saved ? 0 : 1;
        }
        if (args.contains("--measure")) return measure(*viewport);
        code = QApplication::exec();
    } catch (const Standard_Failure &e) {
        std::printf("OCCT error: %s\n", e.what());
        code = 2;
    }
    return code;
}
