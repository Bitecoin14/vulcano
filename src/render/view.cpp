// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The 3D view of the window. OCCT draws into a picture that Qt provides, and says which face or edge is under the mouse. This file
// connects the two: it hands over finished triangles, translates between OCCT's objects and our names, and never lets OCCT open a
// window of its own.
#ifdef _WIN32
#include <windows.h> // before OCCT, which switches parts of it off
#endif
#include "view.hpp"

#include "error.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf_report.hpp"
#include "render.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

#include <AIS_ColoredShape.hxx>
#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_ViewCube.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_NeutralWindow.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Graphic3d_ArrayOfPoints.hxx>
#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_AspectMarker3d.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <Graphic3d_RenderingParams.hxx>
#include <Image_PixMap.hxx>
#include <OpenGl_Context.hxx>
#include <OpenGl_FrameBuffer.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Poly_Triangulation.hxx>
#include <Prs3d_LineAspect.hxx>
#include <SelectMgr_Filter.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <StdSelect_ViewerSelector3d.hxx>

namespace cad::render {

struct Ready::Data {
    TopoDS_Shape shape; // a copy with triangles
    bool named = false;
    ShapeMap faces, edges;
    std::vector<Picked> about_faces, about_edges; // in the order of the maps
    std::size_t triangles = 0;
};

namespace {

// OCCT turns its colours into those of the screen with a simpler formula than the exact one. This is its opposite, so that the colours
// on the screen are the ones that were asked for.
Quantity_Color quantity(const Colour &c) { return {std::pow(c.red, 2.2), std::pow(c.green, 2.2), std::pow(c.blue, 2.2), Quantity_TOC_RGB}; }

const std::map<std::string, V3d_TypeOfOrientation> &directions() {
    // Left and right belong to somebody who looks at the front, as everywhere else in the program.
    static const std::map<std::string, V3d_TypeOfOrientation> all{
        {"front", V3d_Yneg}, {"back", V3d_Ypos}, {"left", V3d_Xneg}, {"right", V3d_Xpos}, {"top", V3d_Zpos}, {"bottom", V3d_Zneg},
        {"iso", V3d_XposYnegZpos}, {"iso_left", V3d_XnegYnegZpos}, {"iso_back", V3d_XposYposZpos}, {"iso_back_left", V3d_XnegYposZpos}, {"iso_below", V3d_XposYnegZneg}};
    return all;
}

// Qt gives us a picture to draw into whose colours are used as they are, so nothing may convert them on the way.
class GivenPicture : public OpenGl_FrameBuffer {
public:
    void BindBuffer(const Handle(OpenGl_Context) & context) override {
        OpenGl_FrameBuffer::BindBuffer(context);
        context->SetFrameBufferSRGB(true, false);
    }
    void BindDrawBuffer(const Handle(OpenGl_Context) & context) override {
        OpenGl_FrameBuffer::BindDrawBuffer(context);
        context->SetFrameBufferSRGB(true, false);
    }
};

} // namespace

namespace {
// Can be selected, but can't be seen. What is selected on it is drawn all the same.
class Selectable : public AIS_Shape {
public:
    using AIS_Shape::AIS_Shape;
    void Compute(const Handle(PrsMgr_PresentationManager) &, const Handle(Prs3d_Presentation) &, const int) override {}
    void BoundingBox(Bnd_Box &box) override { box = AIS_Shape::BoundingBox(); } // otherwise that of what is drawn, which is nothing
};

// Draws an Overlay. Everything with the same look goes to the graphics card in one piece.
class Over : public AIS_InteractiveObject {
public:
    Overlay what;
    double scale = 1;

private:
    void Compute(const Handle(PrsMgr_PresentationManager) &, const Handle(Prs3d_Presentation) & picture, const int) override {
        picture->SetInfiniteState(true); // has no part in "show everything", and is never left out
        for (std::size_t s = 0; s < what.styles.size(); ++s) {
            const Overlay::Style &style = what.styles[s];
            int points = 0;
            for (const Overlay::Line &l : what.lines)
                if (l.style == s && l.points.size() > 1) points += 2 * (static_cast<int>(l.points.size()) - 1);
            if (points > 0) {
                const Handle(Graphic3d_ArrayOfSegments) all = new Graphic3d_ArrayOfSegments(points);
                for (const Overlay::Line &l : what.lines)
                    for (std::size_t i = 1; l.style == s && i < l.points.size(); ++i)
                        for (const Vec3 &p : {l.points[i - 1], l.points[i]}) all->AddVertex(p.x, p.y, p.z);
                const Handle(Graphic3d_Group) group = picture->NewGroup();
                group->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(quantity(style.colour), style.dashed ? Aspect_TOL_DASH : Aspect_TOL_SOLID, static_cast<float>(style.width * scale)));
                group->AddPrimitiveArray(all, false);
            }
        }
        std::map<const Sign *, std::vector<const Overlay::Mark *>> by_sign;
        std::vector<const Sign *> order; // not that of the addresses
        for (const Overlay::Mark &m : what.marks) {
            auto &list = by_sign[m.sign.get()];
            if (list.empty()) order.push_back(m.sign.get());
            list.push_back(&m);
        }
        for (const Sign *sign : order) {
            const auto &list = by_sign[sign];
            const Handle(Graphic3d_ArrayOfPoints) points = new Graphic3d_ArrayOfPoints(static_cast<int>(list.size()));
            for (const Overlay::Mark *m : list) points->AddVertex(m->at.x, m->at.y, m->at.z);
            const Handle(Graphic3d_Group) group = picture->NewGroup();
            group->SetGroupPrimitivesAspect(look_of(list.front()->sign));
            group->AddPrimitiveArray(points, false);
        }
        std::erase_if(looks_, [&](const auto &known) { return !by_sign.contains(known.first.get()); }); // old texts
    }
    void ComputeSelection(const Handle(SelectMgr_Selection) &, const int) override {}

    // The graphics card gets each sign only once.
    const Handle(Graphic3d_AspectMarker3d) & look_of(const std::shared_ptr<const Sign> &sign) {
        for (const auto &[known, made] : looks_)
            if (known == sign) return made;
        // OCCT 8.0.1 stretches a marker to a square, so the sign gets empty borders. It also expects the lowest row first.
        const auto side = static_cast<std::size_t>(std::max(sign->width, sign->height)), width = static_cast<std::size_t>(sign->width), height = static_cast<std::size_t>(sign->height);
        const Handle(Image_PixMap) pixels = new Image_PixMap();
        pixels->InitZero(Image_Format_RGBA, side, side);
        pixels->SetTopDown(true);
        for (std::size_t y = 0; y < height; ++y)
            std::copy_n(sign->rgba.data() + y * width * 4, width * 4, pixels->ChangeRow(side - 1 - (side - height) / 2 - y) + (side - width) / 2 * 4);
        return looks_.emplace_back(sign, new Graphic3d_AspectMarker3d(pixels)).second;
    }
    std::vector<std::pair<std::shared_ptr<const Sign>, Handle(Graphic3d_AspectMarker3d)>> looks_;
};

// Leaves out what has no name, such as the line where a round face meets itself.
class OnlyNamed : public SelectMgr_Filter {
public:
    explicit OnlyNamed(std::function<bool(const Handle(SelectMgr_EntityOwner) &)> good) : good_(std::move(good)) {}
    bool IsOk(const Handle(SelectMgr_EntityOwner) & owner) const override { return good_(owner); }

private:
    std::function<bool(const Handle(SelectMgr_EntityOwner) &)> good_;
};
} // namespace

static std::size_t triangles_of(const TopoDS_Shape &face) {
    TopLoc_Location place;
    const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(TopoDS::Face(face), place);
    return mesh.IsNull() ? 0 : static_cast<std::size_t>(mesh->NbTriangles());
}

Ready::Ready(std::string name, const geometry::Shape &shape) : name_(std::move(name)), data_(std::make_shared<Data>()) {
    perf::Zone zone(perf::Subsystem::Meshing);
    geometry::guarded("Making triangles for the view", [&] {
        const naming::NamedShape &model = shape.get();
        Data &d = *data_;
        // Shapes never change, and the kernel stores triangles inside them, so this works on a copy. Its parts have the same order.
        d.shape = BRepBuilderAPI_Copy(model.shape, true, false).Shape();
        const geometry::Measures m = geometry::measure(shape);
        const double size = std::hypot(m.high.x - m.low.x, m.high.y - m.low.y, m.high.z - m.low.z);
        BRepMesh_IncrementalMesh(d.shape, std::clamp(size / 2000, 0.0001, 100.0), false, 0.2, true);

        ShapeMap faces, edges;
        TopExp::MapShapes(model.shape, TopAbs_FACE, faces);
        TopExp::MapShapes(d.shape, TopAbs_FACE, d.faces);
        TopExp::MapShapes(d.shape, TopAbs_EDGE, d.edges);
        ShapeToShapes around;
        TopExp::MapShapesAndAncestors(model.shape, TopAbs_EDGE, TopAbs_FACE, around);
        TopExp::MapShapes(model.shape, TopAbs_EDGE, edges);
        if (faces.Extent() != d.faces.Extent() || edges.Extent() != d.edges.Extent()) throw Error("The copy for the view has other faces or edges than the body.");
        const auto name_of = [&](const TopoDS_Shape &face) {
            const auto it = model.names.find(face);
            return it == model.names.end() ? std::string() : it->second;
        };
        for (int i = 1; i <= faces.Extent(); ++i) {
            Picked face{Picked::Kind::Face, name_, {name_of(faces(i))}, true, {}, {}};
            if (const BRepAdaptor_Surface surface(TopoDS::Face(faces(i))); surface.GetType() == GeomAbs_Plane) {
                gp_Dir out = surface.Plane().Axis().Direction();
                if (!surface.Plane().Direct()) out.Reverse(); // the kernel's normal is x cross y
                if (faces(i).Orientation() == TopAbs_REVERSED) out.Reverse();
                face.normal = {out.X(), out.Y(), out.Z()};
            }
            d.about_faces.push_back(std::move(face));
            d.triangles += triangles_of(d.faces(i));
        }
        std::map<std::vector<std::string>, int> count;
        for (int i = 1; i <= edges.Extent(); ++i) {
            const TopoDS_Edge edge = TopoDS::Edge(edges(i));
            std::set<std::string> names;
            for (const TopoDS_Shape &face : around.FindFromKey(edge)) names.insert(name_of(face));
            Picked p{Picked::Kind::Edge, name_, {names.begin(), names.end()}, true, {}, {}};
            // The line where a round face meets itself is not an edge that anybody wants to select.
            if (BRep_Tool::Degenerated(edge) || names.size() != 2 || names.count("")) p.faces.clear();
            else {
                const gp_Pnt middle = naming::edge_position(edge);
                p.position = {middle.X(), middle.Y(), middle.Z()};
                ++count[p.faces];
            }
            d.about_edges.push_back(std::move(p));
        }
        for (Picked &p : d.about_edges) p.alone = p.faces.empty() || count[p.faces] == 1;
        d.named = true;
    });
}

Ready::Ready(std::string name, const geometry::Mesh &mesh) : name_(std::move(name)), data_(std::make_shared<Data>()) {
    if (mesh.triangles.empty()) throw Error("The mesh has no triangles.");
    Handle(Poly_Triangulation) all = new Poly_Triangulation(static_cast<int>(mesh.points.size()), static_cast<int>(mesh.triangles.size()), false);
    for (std::size_t i = 0; i < mesh.points.size(); ++i) all->SetNode(static_cast<int>(i) + 1, gp_Pnt(mesh.points[i].x, mesh.points[i].y, mesh.points[i].z));
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        const auto &t = mesh.triangles[i];
        all->SetTriangle(static_cast<int>(i) + 1, Poly_Triangle(static_cast<int>(t[0]) + 1, static_cast<int>(t[1]) + 1, static_cast<int>(t[2]) + 1));
    }
    TopoDS_Face face;
    BRep_Builder().MakeFace(face, all);
    data_->shape = face;
    data_->triangles = mesh.triangles.size();
}

std::size_t Ready::triangles() const { return data_->triangles; }

std::vector<std::pair<std::string, std::size_t>> Ready::triangles_of_faces() const {
    if (!data_->named) return {{std::string(), data_->triangles}};
    std::vector<std::pair<std::string, std::size_t>> out;
    for (int i = 1; i <= data_->faces.Extent(); ++i) out.emplace_back(data_->about_faces[static_cast<std::size_t>(i) - 1].text(), triangles_of(data_->faces(i)));
    return out;
}

std::string Picked::text() const { return faces.empty() ? body : faces.size() == 1 ? faces[0] : faces[0] + " & " + faces[1]; }
bool Picked::operator==(const Picked &o) const {
    return kind == o.kind && body == o.body && faces == o.faces && std::abs(position.x - o.position.x) + std::abs(position.y - o.position.y) + std::abs(position.z - o.position.z) < 1e-6;
}

struct View::Inside {
    struct Shown {
        std::shared_ptr<const Ready> body;
        Handle(AIS_Shape) object;
    };
    // Makes the list hold exactly these bodies. What is there already stays.
    template <class Make> void update(std::vector<Shown> &list, const std::vector<std::shared_ptr<const Ready>> &wanted, Make &&make) {
        std::vector<Shown> next;
        for (const auto &body : wanted) {
            const auto same = std::find_if(list.begin(), list.end(), [&](const Shown &s) { return s.body == body; });
            next.push_back(same != list.end() ? *same : Shown{body, make(*body)});
        }
        for (const Shown &s : list)
            if (std::none_of(next.begin(), next.end(), [&](const Shown &n) { return n.object == s.object; })) context->Remove(s.object, false);
        list = std::move(next);
    }
    Handle(OpenGl_GraphicDriver) driver;
    Handle(V3d_Viewer) viewer;
    Handle(V3d_View) view;
    Handle(AIS_InteractiveContext) context;
    Handle(Aspect_NeutralWindow) window;
    Handle(AIS_ViewCube) cube;
    std::vector<Shown> shown, selectable;
    Handle(Graphic3d_ClipPlane) section; // null without one. Each body has it, because the cube must stay whole
    Handle(Over) over; // null without an overlay
    std::vector<Handle(AIS_Shape)> pointed_out;
    perf::Series pictures{perf::Subsystem::Rendering};
    bool heat = false;
    std::size_t heaviest = 1; // triangles of one face, of all that are shown
    ViewColours colours;
    Vec3 clicked;
    double scale = 1;
    bool fit_next = false;       // when the size of the picture is known
    bool only_highlight = false; // the bodies and the direction are the same as in the last picture

    void colour(const Handle(AIS_Shape) & object) const {
        object->SetColor(quantity(colours.body));
        const Handle(Prs3d_Drawer) &look = object->Attributes();
        look->SetAutoTriangulation(false);
        look->SetFaceBoundaryDraw(true);
        look->SetFaceBoundaryAspect(new Prs3d_LineAspect(quantity(colours.line), Aspect_TOL_SOLID, 1.2 * scale));
    }
    // Bodies are shown as they are, or with a colour for each face.
    Handle(AIS_Shape) made(const Ready &body) const {
        if (!heat) return new AIS_Shape(body.data().shape);
        const Handle(AIS_ColoredShape) object = new AIS_ColoredShape(body.data().shape);
        const ShapeMap &faces = body.data().faces;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const int level = perf::heat_level(static_cast<double>(triangles_of(faces(i))) / static_cast<double>(heaviest));
            object->SetCustomColor(faces(i), quantity(colours.heat[static_cast<std::size_t>(std::max(level, 1)) - 1]));
            const Handle(AIS_ColoredDrawer) look = object->CustomAspects(faces(i)); // a colour of its own takes the edges of the face with it
            look->SetFaceBoundaryDraw(true);
            look->SetFaceBoundaryAspect(new Prs3d_LineAspect(quantity(colours.line), Aspect_TOL_SOLID, 1.2 * scale));
        }
        return Handle(AIS_Shape)(object.get());
    }
    // Fills the cut in a darker colour of the bodies, without light, so that it can't be mistaken for one of their faces.
    void colour_section() const {
        const Handle(Graphic3d_AspectFillArea3d) look = new Graphic3d_AspectFillArea3d();
        look->SetInteriorStyle(Aspect_IS_SOLID);
        look->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        look->SetInteriorColor(quantity({colours.body.red * 0.7, colours.body.green * 0.7, colours.body.blue * 0.7}));
        section->SetCappingAspect(look);
    }
    // Edges are thin, so they are also found a few pixels away. Faces only where they are.
    void set_reach(const Handle(AIS_Shape) & object) const {
        context->SetSelectionSensitivity(object, AIS_Shape::SelectionMode(TopAbs_EDGE), std::max(1, static_cast<int>(std::lround(4 * scale))));
        context->SetSelectionSensitivity(object, AIS_Shape::SelectionMode(TopAbs_FACE), 2); // 1 would mean "as far as anything else" (OCCT 8.0.1)
    }
    void highlight() {
        const std::pair<Prs3d_TypeOfHighlight, Colour> styles[] = {{Prs3d_TypeOfHighlight_LocalDynamic, colours.hover}, {Prs3d_TypeOfHighlight_Dynamic, colours.hover},
                                                                  {Prs3d_TypeOfHighlight_LocalSelected, colours.selected}, {Prs3d_TypeOfHighlight_Selected, colours.selected}};
        for (const auto &[type, c] : styles) {
            const Handle(Prs3d_Drawer) &look = context->HighlightStyle(type);
            look->SetColor(quantity(c));
            look->SetDisplayMode(AIS_Shaded);
            for (const auto set : {&Prs3d_Drawer::SetLineAspect, &Prs3d_Drawer::SetWireAspect, &Prs3d_Drawer::SetFaceBoundaryAspect, &Prs3d_Drawer::SetFreeBoundaryAspect, &Prs3d_Drawer::SetUnFreeBoundaryAspect})
                (look.get()->*set)(new Prs3d_LineAspect(quantity(c), Aspect_TOL_SOLID, 3.5 * scale));
        }
    }
    void draw_cube() {
        const int pixels = static_cast<int>(std::lround(scale * 44));
        cube->SetSize(pixels);
        cube->SetFontHeight(pixels * 0.27);
        cube->SetBoxColor(quantity(colours.cube));
        cube->SetTextColor(quantity(colours.cube_text));
        cube->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_TriedronPers, Aspect_TOTP_RIGHT_UPPER, NCollection_Vec2<int>(static_cast<int>(scale * 66), static_cast<int>(scale * 66))));
    }
    const Picked *about(const Handle(SelectMgr_EntityOwner) & owner) const {
        const Handle(StdSelect_BRepOwner) part = Handle(StdSelect_BRepOwner)::DownCast(owner);
        if (part.IsNull() || !part->HasShape()) return nullptr;
        for (const Shown &s : selectable) {
            if (s.object != part->Selectable()) continue;
            const Ready::Data &d = s.body->data();
            const bool edge = part->Shape().ShapeType() == TopAbs_EDGE;
            const int i = (edge ? d.edges : d.faces).FindIndex(part->Shape());
            if (i == 0 || !d.named) return nullptr;
            const Picked &p = (edge ? d.about_edges : d.about_faces)[static_cast<std::size_t>(i) - 1];
            return p.faces.empty() ? nullptr : &p;
        }
        return nullptr;
    }
};

View::View([[maybe_unused]] void *display) : in_(std::make_unique<Inside>()) {
    Inside &v = *in_;
#ifdef _WIN32
    const Handle(Aspect_DisplayConnection) screen = new Aspect_DisplayConnection();
#else
    const Handle(Aspect_DisplayConnection) screen = display ? new Aspect_DisplayConnection(static_cast<Aspect_XDisplay *>(display)) : new Aspect_DisplayConnection();
#endif
    v.driver = new OpenGl_GraphicDriver(screen, false);
    v.driver->ChangeOptions().buffersNoSwap = true; // the window shows the picture when it is finished
    v.driver->ChangeOptions().buffersOpaqueAlpha = true;
    v.driver->ChangeOptions().contextCompatible = true;
    v.driver->ChangeOptions().suppressExtraMsg = true;
    v.viewer = new V3d_Viewer(v.driver);
    Handle(V3d_DirectionalLight) lamp = new V3d_DirectionalLight(gp_Dir(0.15, -0.4, -0.9), Quantity_NOC_WHITE);
    lamp->SetHeadlight(true); // moves with the viewer, so what is in front is never dark
    v.viewer->AddLight(lamp);
    v.viewer->AddLight(new V3d_AmbientLight(Quantity_Color(0.35, 0.35, 0.35, Quantity_TOC_RGB)));
    v.viewer->SetLightOn();
    v.view = v.viewer->CreateView();
    v.view->SetImmediateUpdate(false);
    v.view->ChangeRenderingParams().NbMsaaSamples = 2; // smooth edges. 4 need 20 MB more for an empty view, and half as much time again on built-in graphics
    v.view->ChangeRenderingParams().FrustumCullingState = Graphic3d_RenderingParams::FrustumCulling_On;
    // The overlay belongs to what is drawn on top of the stored picture of the model.
    Graphic3d_ZLayerSettings top = v.viewer->ZLayerSettings(Graphic3d_ZLayerId_Topmost);
    top.SetImmediate(true), top.SetEnableDepthTest(false), top.SetEnableDepthWrite(false);
    v.viewer->SetZLayerSettings(Graphic3d_ZLayerId_Topmost, top);
    v.context = new AIS_InteractiveContext(v.viewer);
    v.context->SetAutoActivateSelection(false);
    v.context->AddFilter(new OnlyNamed([&v](const Handle(SelectMgr_EntityOwner) & owner) { return Handle(StdSelect_BRepOwner)::DownCast(owner).IsNull() || v.about(owner); }));
    v.cube = new AIS_ViewCube();
    v.cube->SetDrawAxes(false);
    v.cube->SetFixedAnimationLoop(false);
    v.cube->SetDuration(0);
    v.cube->SetAutoStartAnimation(false);
}

View::~View() = default;

void View::start(int width, int height, [[maybe_unused]] std::uintptr_t window) {
    Inside &v = *in_;
    geometry::guarded("Starting the 3D view", [&] {
        const Handle(OpenGl_Context) context = new OpenGl_Context();
        // Not the strict mode ("core profile"), because that one only draws thin lines, and selected edges have to stand out.
        if (!context->Init(false)) throw Error("The graphics driver gave no OpenGL picture to draw into.");
        if (!context->IsGlGreaterEqual(3, 3)) throw Error("The 3D view needs OpenGL 3.3, but this computer only offers " + std::to_string(context->VersionMajor()) + "." + std::to_string(context->VersionMinor()) + ". A newer graphics driver may help.");
        Aspect_Drawable native = 0;
#ifdef _WIN32
        native = reinterpret_cast<Aspect_Drawable>(WindowFromDC(wglGetCurrentDC()));
#else
        native = static_cast<Aspect_Drawable>(window);
#endif
        const bool first = v.window.IsNull();
        if (first) v.window = new Aspect_NeutralWindow(), v.window->SetVirtual(true);
        v.window->SetNativeHandle(native);
        v.window->SetSize(width, height);
        v.view->SetWindow(v.window, context->RenderingContext());
        if (first) {
            v.view->SetProj(V3d_XposYnegZpos);
            v.draw_cube();
            v.context->Display(v.cube, 0, 0, false);
        }
        v.only_highlight = false;
    });
}

void View::draw(int width, int height) {
    Inside &v = *in_;
    if (v.window.IsNull()) return;
    const std::uint64_t start = perf::now_ns();
    geometry::guarded("Drawing", [&] {
        const Handle(OpenGl_Context) &context = v.driver->GetSharedContext();
        if (context.IsNull()) throw Error("The 3D view has no graphics to draw with.");
        Handle(OpenGl_FrameBuffer) picture = context->DefaultFrameBuffer();
        if (picture.IsNull()) {
            picture = new GivenPicture();
            context->SetDefaultFrameBuffer(picture);
        }
        // This comes first, because resizing the view makes OCCT forget which picture is bound.
        if (!picture->InitWrapper(context)) throw Error("The picture to draw into can't be used.");
        int w = 0, h = 0;
        v.window->Size(w, h);
        if (w != width || h != height) {
            v.window->SetSize(width, height);
            v.view->MustBeResized();
            v.view->Invalidate();
            v.only_highlight = false;
        }
        if (v.fit_next && !v.shown.empty()) v.view->FitAll(0.12, false), v.only_highlight = false;
        v.fit_next = false;
        v.view->InvalidateImmediate();
        if (v.only_highlight) {
            // OCCT 8.0.1 frees what is no longer drawn only in Redraw(). Without this, every new overlay left its memory behind until the
            // view was turned: 1.4 GB after 400 pictures of a large sketch.
            context->ReleaseDelayed();
            v.view->RedrawImmediate();
        } else v.view->Redraw();
        v.only_highlight = true;
    });
    v.pictures.add(start, perf::now_ns() - start);
}

void View::set_scale(double scale) {
    Inside &v = *in_;
    if (std::abs(v.scale - scale) < 1e-9) return;
    v.scale = scale;
    for (const Inside::Shown &s : v.selectable) v.set_reach(s.object);
    set_colours(v.colours); // lines and the cube depend on it
}

std::string View::graphics() const {
    StringPairs info;
    in_->view->DiagnosticInformation(info, Graphic3d_DiagnosticInfo_Device);
    std::string name, version;
    for (StringPairs::Iterator it(info); it.More(); it.Next()) {
        const std::string key = it.Key().ToCString();
        if (key == "GLdevice") name = it.Value().ToCString();
        if (key == "GLversion") version = it.Value().ToCString();
    }
    return name + ", OpenGL " + version;
}

void View::set_colours(const ViewColours &colours) {
    Inside &v = *in_;
    v.colours = colours;
    v.view->SetBackgroundColor(quantity(colours.background));
    if (!v.section.IsNull()) v.colour_section();
    v.highlight();
    v.draw_cube();
    if (v.context->IsDisplayed(v.cube)) v.context->Redisplay(v.cube, false);
    for (const Inside::Shown &s : v.shown) {
        v.colour(s.object);
        v.context->Redisplay(s.object, false);
    }
    if (v.heat) v.heat = false, set_heat(true); // with the new colours
    v.only_highlight = false;
}

void View::show(const std::vector<std::shared_ptr<const Ready>> &visible, const std::vector<std::shared_ptr<const Ready>> &selectable) {
    Inside &v = *in_;
    perf::Zone zone(perf::Subsystem::Rendering);
    geometry::guarded("Showing the model", [&] {
        if (v.heat) { // a new heaviest face changes the colours of all others
            std::size_t most = 1;
            for (const auto &body : visible)
                for (const auto &face : body->triangles_of_faces()) most = std::max(most, face.second);
            if (most != v.heaviest) v.update(v.shown, {}, [&](const Ready &body) { return v.made(body); });
            v.heaviest = most;
        }
        v.update(v.shown, visible, [&](const Ready &body) {
            Handle(AIS_Shape) object = v.made(body);
            v.colour(object);
            if (!v.section.IsNull()) object->AddClipPlane(v.section);
            v.context->Display(object, AIS_Shaded, -1, false);
            return object;
        });
        std::vector<std::shared_ptr<const Ready>> named;
        std::copy_if(selectable.begin(), selectable.end(), std::back_inserter(named), [](const auto &body) { return body->data().named; });
        v.update(v.selectable, named, [&](const Ready &body) {
            Handle(AIS_Shape) object = new Selectable(body.data().shape);
            if (!v.section.IsNull()) object->AddClipPlane(v.section); // what is cut away can't be selected
            object->Attributes()->SetAutoTriangulation(false);
            // The first selection mode must be given here: a shape displayed without one can never be selected (OCCT 8.0.1).
            v.context->Display(object, AIS_Shaded, AIS_Shape::SelectionMode(TopAbs_FACE), false);
            v.context->Activate(object, AIS_Shape::SelectionMode(TopAbs_EDGE));
            v.set_reach(object);
            return object;
        });
        v.only_highlight = false;
    });
}

void View::set_heat(bool on) {
    Inside &v = *in_;
    if (v.heat == on) return;
    v.heat = on;
    std::vector<std::shared_ptr<const Ready>> visible, selectable;
    for (const Inside::Shown &s : v.shown) visible.push_back(s.body);
    for (const Inside::Shown &s : v.selectable) selectable.push_back(s.body);
    show({}, selectable); // so that all are made again
    show(visible, selectable);
}

void View::point_out(const std::function<bool(const std::string &face)> &which) {
    Inside &v = *in_;
    geometry::guarded("Lighting up faces", [&] {
        for (const auto &object : v.pointed_out) v.context->Remove(object, false);
        v.pointed_out.clear();
        v.only_highlight = false;
        if (!which) return;
        for (const Inside::Shown &s : v.shown) {
            const Ready::Data &d = s.body->data();
            if (!d.named) continue;
            TopoDS_Compound faces;
            BRep_Builder().MakeCompound(faces);
            bool any = false;
            for (int i = 1; i <= d.faces.Extent(); ++i)
                if (which(d.about_faces[static_cast<std::size_t>(i) - 1].text())) BRep_Builder().Add(faces, d.faces(i)), any = true;
            if (!any) continue;
            Handle(AIS_Shape) object = new AIS_Shape(faces);
            v.colour(object);
            object->SetColor(quantity(v.colours.hover));
            object->SetZLayer(Graphic3d_ZLayerId_Top); // the same triangles as the body, drawn after it
            if (!v.section.IsNull()) object->AddClipPlane(v.section);
            v.context->Display(object, AIS_Shaded, -1, false);
            v.pointed_out.push_back(object);
        }
    });
}

void View::finish_recording() { in_->pictures.finish(); }

void View::set_section(const std::optional<Section> &section) {
    Inside &v = *in_;
    geometry::guarded("Cutting the view", [&] {
        const auto each = [&](auto &&what) {
            for (const auto *list : {&v.shown, &v.selectable})
                for (const Inside::Shown &s : *list) what(s.object);
        };
        if (section) {
            const bool fresh = v.section.IsNull();
            if (fresh) v.section = new Graphic3d_ClipPlane(), v.colour_section();
            // OCCT keeps the side to which its plane points.
            v.section->SetEquation(gp_Pln(gp_Pnt(section->point.x, section->point.y, section->point.z), gp_Dir(-section->normal.x, -section->normal.y, -section->normal.z)));
            v.section->SetCapping(section->filled);
            if (fresh) each([&](const Handle(AIS_Shape) & object) { object->AddClipPlane(v.section); });
        } else if (!v.section.IsNull()) {
            each([&](const Handle(AIS_Shape) & object) { object->RemoveClipPlane(v.section); });
            v.section.Nullify();
        }
        v.only_highlight = false;
    });
}

void View::set_overlay(Overlay overlay) {
    Inside &v = *in_;
    geometry::guarded("Drawing over the view", [&] {
        if (overlay.lines.empty() && overlay.marks.empty()) {
            if (!v.over.IsNull()) v.context->Remove(v.over, false), v.over.Nullify();
            return;
        }
        const bool fresh = v.over.IsNull();
        if (fresh) {
            v.over = new Over();
            v.over->SetZLayer(Graphic3d_ZLayerId_Topmost);
        }
        v.over->what = std::move(overlay), v.over->scale = v.scale;
        if (fresh) v.context->Display(v.over, 0, -1, false);
        else v.context->Redisplay(v.over, false);
    });
}

void View::begin_turn(int x, int y) { in_->view->StartRotation(x, y); }
void View::turn(int x, int y) { in_->view->Rotation(x, y), in_->only_highlight = false; }
void View::move(int dx, int dy) { in_->view->Pan(dx, -dy), in_->only_highlight = false; }
void View::zoom(int x, int y, double steps) {
    in_->view->StartZoomAtPoint(x, y);
    in_->view->ZoomAtPoint(0, 0, static_cast<int>(std::lround(steps * 15)), 0);
    in_->only_highlight = false;
}
void View::fit() { in_->fit_next = true; }
void View::look(const std::string &from) {
    const auto it = directions().find(from);
    if (it == directions().end()) throw Error("There is no view called \"" + from + "\"." + did_you_mean(from, view_names()));
    in_->view->SetProj(it->second);
    fit();
    in_->only_highlight = false;
}

std::array<double, 2> View::on_screen(const Vec3 &point) const {
    double x = 0, y = 0;
    in_->view->Project(point.x, point.y, point.z, x, y); // on the plane of the view, in mm from its middle
    int w = 0, h = 0;
    in_->window->Size(w, h);
    const double scale = h / in_->view->Camera()->Scale();
    return {w / 2.0 + x * scale, h / 2.0 - y * scale};
}

bool View::hover(int x, int y) {
    Inside &v = *in_;
    if (v.window.IsNull()) return false;
    const Handle(SelectMgr_EntityOwner) before = v.context->HasDetected() ? v.context->DetectedOwner() : Handle(SelectMgr_EntityOwner)();
    v.context->MoveTo(x, y, v.view, false);
    return (v.context->HasDetected() ? v.context->DetectedOwner() : Handle(SelectMgr_EntityOwner)()) != before;
}

bool View::leave() { return in_->context->ClearDetected(false); }

bool View::click(int x, int y, bool add) {
    Inside &v = *in_;
    hover(x, y);
    if (v.context->HasDetected())
        if (const Handle(AIS_ViewCubeOwner) side = Handle(AIS_ViewCubeOwner)::DownCast(v.context->DetectedOwner()); !side.IsNull()) {
            v.view->SetProj(side->MainOrientation());
            fit();
            v.only_highlight = false;
            return false;
        }
    if (v.context->HasDetected() && v.about(v.context->DetectedOwner())) {
        const gp_Pnt at = v.context->MainSelector()->PickedPoint(1);
        v.clicked = {at.X(), at.Y(), at.Z()};
        v.context->SelectDetected(add ? AIS_SelectionScheme_XOR : AIS_SelectionScheme_Replace);
    }
    else if (!add) v.context->ClearSelected(false);
    v.only_highlight = false;
    return true;
}

void View::clear_selection() { in_->context->ClearSelected(false), in_->only_highlight = false; }

std::vector<Picked> View::selection() const {
    std::vector<Picked> out;
    for (in_->context->InitSelected(); in_->context->MoreSelected(); in_->context->NextSelected())
        if (const Picked *p = in_->about(in_->context->SelectedOwner())) out.push_back(*p);
    return out;
}

Vec3 View::clicked() const { return in_->clicked; }

std::vector<Picked> View::under_mouse() const {
    if (in_->context->HasDetected())
        if (const Picked *p = in_->about(in_->context->DetectedOwner())) return {*p};
    return {};
}

} // namespace cad::render
