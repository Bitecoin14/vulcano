// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The 3D view of the window (features UI-01 and UI-02): shows bodies, turns them, and says what is under the mouse. It draws with the
// OpenGL context that is current and knows nothing about windows. OCCT, which does the drawing, is not visible from outside.
#pragma once
#include "mesh.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cad::render {

// A body with its triangles, ready to be shown. Making one can take a while and works in any thread. Showing it is quick.
class Ready {
public:
    struct Data;
    Ready(std::string name, const geometry::Shape &shape);  // a body
    Ready(std::string name, const geometry::Mesh &mesh);    // an imported mesh. It has no faces or edges to select
    const std::string &name() const { return name_; }
    const Data &data() const { return *data_; }
    std::size_t triangles() const;
    // The names of the faces with the number of their triangles. A mesh has one entry, without a name.
    std::vector<std::pair<std::string, std::size_t>> triangles_of_faces() const;

private:
    std::string name_;
    std::shared_ptr<Data> data_;
};

// Something that was selected in the view.
struct Picked {
    enum class Kind { Face, Edge };
    Kind kind = Kind::Face;
    std::string body;
    std::vector<std::string> faces; // the name of the face, or of the two that meet at the edge
    bool alone = true;              // edges: no other edge lies between the same two faces
    Vec3 position;                  // edges: the middle of a line or the centre of a circle, to tell it from the others
    Vec3 normal;                    // flat faces: points out of the body. Otherwise [0, 0, 0]

    std::string text() const; // as "vulcano measure" understands it, such as "base/top & base/left"
    bool operator==(const Picked &other) const;
};

struct Colour {
    double red = 0, green = 0, blue = 0; // 0 to 1, as on the screen
};
struct ViewColours {
    Colour background, body, line, hover, selected, cube, cube_text;
    std::array<Colour, 7> heat{}; // for View::set_heat, from little to much
};

// A small picture that has the same size on the screen however far away it is, such as a symbol or the text of a dimension. "rgba" goes
// row by row from the top. Use the same one again for the same picture: the graphics card then gets it only once.
struct Sign {
    int width = 0, height = 0; // in real pixels
    std::vector<std::uint8_t> rgba;
};

// What lies over the model, such as a sketch. It is never hidden by a body, and changing it does not draw the model again.
struct Overlay {
    struct Style {
        Colour colour;
        double width = 1.6; // on a screen without scaling
        bool dashed = false;
    };
    struct Line {
        std::vector<Vec3> points; // joined one after the other
        std::size_t style = 0;
    };
    struct Mark {
        Vec3 at; // the middle of the sign
        std::shared_ptr<const Sign> sign;
    };
    std::vector<Style> styles;
    std::vector<Line> lines;
    std::vector<Mark> marks;
};

// A cut through everything that is shown. What lies on the side to which "normal" points is taken away.
struct Section {
    Vec3 point, normal;
    bool filled = true; // the cut faces look solid. Otherwise one sees into the bodies
};

class View {
public:
    // On Linux it needs the connection to the screen that the window uses (Display *). With one of its own, closing it takes away what
    // the graphics driver still needs.
    explicit View(void *display = nullptr);
    ~View();

    // Call these with the OpenGL context current and the picture to draw into bound. "start" is needed again after a new context, and
    // throws Error if the computer's graphics are not good enough. Sizes are in real pixels. "window" is the number of a real
    // window that fits the context (Linux only): OCCT reads its properties, and crashes if there is only a hidden buffer.
    void start(int width, int height, std::uintptr_t window = 0);
    void draw(int width, int height);
    void set_scale(double scale); // of the screen, such as 1.5
    std::string graphics() const; // what draws, such as "Intel(R) UHD Graphics, OpenGL 3.3"

    void set_colours(const ViewColours &colours);
    // Bodies that were shown before stay as they are, together with what is selected on them.
    void show(const std::vector<std::shared_ptr<const Ready>> &bodies) { show(bodies, bodies); }
    // For a preview: shows some bodies, while the faces and edges of others can be selected.
    void show(const std::vector<std::shared_ptr<const Ready>> &visible, const std::vector<std::shared_ptr<const Ready>> &selectable);

    void set_section(const std::optional<Section> &section);
    void set_overlay(Overlay overlay); // an empty one takes it away
    // Colours every face by its triangles, compared with the face that has the most.
    void set_heat(bool on);
    // Lights up the faces for which "which" is true, without selecting them. Null: none.
    void point_out(const std::function<bool(const std::string &face)> &which);
    void finish_recording(); // before the recorder is read, see perf::Series

    // Moving the view. Positions are in pixels from the top left corner.
    void begin_turn(int x, int y);
    void turn(int x, int y);
    void move(int dx, int dy);
    void zoom(int x, int y, double steps); // towards this point
    void fit(); // with the next picture
    void look(const std::string &from); // one of view_names()
    std::array<double, 2> on_screen(const Vec3 &point) const; // where it is seen, in pixels

    // Selecting. The first two return whether the picture changes.
    bool hover(int x, int y);
    bool leave();
    // Selects what is under the mouse, or nothing. "add" keeps what was selected before, and removes what is clicked again. Returns
    // false if a side of the cube was clicked, which turns the view instead.
    bool click(int x, int y, bool add);
    void clear_selection();
    std::vector<Picked> selection() const;
    std::vector<Picked> under_mouse() const; // one or none
    Vec3 clicked() const;                    // the point on the model that was clicked last

private:
    struct Inside;
    std::unique_ptr<Inside> in_;
};

} // namespace cad::render
