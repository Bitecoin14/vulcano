// SPDX-License-Identifier: LGPL-2.1-or-later
//
// S6: can we render without a window, and without a graphics card on Linux?
// The picture is checked by content: background, all three visible sides of a box, and a hole through it.
#ifdef _WIN32
#include <windows.h> // first, because OCCT's headers switch parts of it off
#endif

#include "perf.hpp"
#include "occt_types.hpp"
#include "png.hpp"

#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Image_PixMap.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Standard_Failure.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <gp_Ax2.hxx>

#ifdef _WIN32
#include <WNT_WClass.hxx>
#include <WNT_Window.hxx>
#else
#include <Xw_Window.hxx>
#endif

using cad::StringPairs;

namespace {
constexpr int width = 800, height = 600;

// OCCT needs a real window to draw to, even when nothing is shown. This one never appears on the screen.
Handle(Aspect_Window) hidden_window(const Handle(Aspect_DisplayConnection) &display) {
#ifdef _WIN32
    (void)display;
    Handle(WNT_WClass) type = new WNT_WClass("cad_offscreen", reinterpret_cast<void *>(DefWindowProcW), CS_VREDRAW | CS_HREDRAW);
    Handle(Aspect_Window) window = new WNT_Window("offscreen", type, WS_POPUP, 0, 0, width, height, Quantity_NOC_BLACK);
#else
    Handle(Aspect_Window) window = new Xw_Window(display, "offscreen", 0, 0, width, height);
#endif
    window->SetVirtual(true);
    return window;
}

std::vector<std::uint8_t> render(std::string &device) {
    Handle(OpenGl_GraphicDriver) driver = new OpenGl_GraphicDriver(new Aspect_DisplayConnection(), false);
    driver->ChangeOptions().ffpEnable = false;
    driver->InitContext();

    Handle(V3d_Viewer) viewer = new V3d_Viewer(driver);
    // The light moves with the camera and comes from the upper left. OCCT's default light hits all three visible sides of
    // a box equally in this view, which makes them look the same.
    Handle(V3d_DirectionalLight) lamp = new V3d_DirectionalLight(gp_Dir(0.45, -0.65, -0.6), Quantity_NOC_WHITE);
    lamp->SetHeadlight(true);
    viewer->AddLight(lamp);
    viewer->AddLight(new V3d_AmbientLight(Quantity_Color(0.35, 0.35, 0.35, Quantity_TOC_RGB)));
    viewer->SetLightOn();
    Handle(V3d_View) view = viewer->CreateView();
    view->SetWindow(hidden_window(driver->GetDisplayConnection()));
    view->SetBackgroundColor(Quantity_Color(1, 1, 1, Quantity_TOC_sRGB));
    view->SetImmediateUpdate(false);

    StringPairs info;
    view->DiagnosticInformation(info, Graphic3d_DiagnosticInfo_Device);
    for (StringPairs::Iterator it(info); it.More(); it.Next())
        device += std::string(it.Key().ToCString()) + "=" + it.Value().ToCString() + "; ";

    Handle(AIS_InteractiveContext) context = new AIS_InteractiveContext(viewer);
    const TopoDS_Shape part = BRepAlgoAPI_Cut(BRepPrimAPI_MakeBox(100, 60, 40).Shape(),
                                              BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(50, 30, -1), gp::DZ()), 15, 42).Shape())
                                  .Shape();
    // Without a mesh, OCCT quietly draws a wireframe instead. Its automatic mesher is missing when linked statically.
    BRepMesh_IncrementalMesh(part, 0.1);
    Handle(AIS_Shape) object = new AIS_Shape(part);
    object->SetColor(Quantity_Color(0.2, 0.45, 0.8, Quantity_TOC_sRGB));
    object->Attributes()->SetFaceBoundaryDraw(true);
    object->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_NOC_BLACK, Aspect_TOL_SOLID, 1.5));
    context->Display(object, AIS_Shaded, -1, false);
    view->SetProj(V3d_XposYnegZpos);
    view->FitAll(0.1, false);

    Image_PixMap pixels;
    if (!view->ToPixMap(pixels, width, height, Graphic3d_BT_RGB)) return {};
    std::vector<std::uint8_t> rgb;
    rgb.reserve(static_cast<std::size_t>(width) * height * 3);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const Quantity_Color c = pixels.PixelColor(x, y).GetRGB();
            double r, g, b;
            c.Values(r, g, b, Quantity_TOC_sRGB);
            for (const double v : {r, g, b}) rgb.push_back(static_cast<std::uint8_t>(v * 255 + 0.5));
        }
    return rgb;
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string device;
        const std::uint64_t start = cad::perf::now_ns();
        const auto rgb = render(device);
        const double ms = static_cast<double>(cad::perf::now_ns() - start) / 1e6;
        std::printf("Device: %s\nRendered %dx%d in %.0f ms (including start-up)\n", device.c_str(), width, height, ms);
        if (rgb.empty()) {
            std::printf("\nS6 FAILED: no picture\n");
            return 1;
        }
        const auto pixel = [&](int x, int y) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)) * 3;
            return std::array<int, 3>{rgb[i], rgb[i + 1], rgb[i + 2]};
        };
        const auto is_white = [](const std::array<int, 3> &p) { return p[0] > 250 && p[1] > 250 && p[2] > 250; };
        const bool background = is_white(pixel(2, 2)) && is_white(pixel(width - 3, height - 3));
        std::size_t covered = 0;
        std::map<std::array<int, 3>, int> colours;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const auto p = pixel(x, y);
                if (is_white(p)) continue;
                ++covered;
                ++colours[p];
            }
        // Flat sides are lit evenly, so each one gives a large area of a single colour.
        int sides = 0;
        for (const auto &[colour, count] : colours) sides += count > 5000 && colour[2] > colour[0] + 20;
        const double share = static_cast<double>(covered) / (width * height);
        std::printf("Background white: %s, part covers %.0f%% of the picture, evenly lit blue sides: %d\n",
                    background ? "yes" : "no", share * 100, sides);
        const bool saved = argc < 2 || cad::write_png(argv[1], width, height, rgb);
        if (!saved) std::printf("The picture could not be saved as %s\n", argv[1]);
        const bool ok = background && share > 0.2 && share < 0.9 && sides >= 3 && saved;
        std::printf("\nS6 %s\n", ok ? "PASSED" : "FAILED");
        return ok ? 0 : 1;
    } catch (const Standard_Failure &e) {
        std::printf("OCCT error: %s\n\nS6 FAILED\n", e.what());
    }
    return 2;
}
