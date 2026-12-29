// SPDX-License-Identifier: LGPL-2.1-or-later
// The 3D view as a part of the window. It only draws when something has changed.
#pragma once
#include "look.hpp"
#include "perf.hpp"
#include "reactions.hpp"

#include <QOpenGLWidget>
#include <QWindow>

#include <functional>
#include <memory>

namespace cad::gui {

// How other programs move the view, so that nobody has to learn it again.
enum class Mouse { Standard, Fusion, SolidWorks, FreeCad };

class Viewport : public QOpenGLWidget {
public:
    explicit Viewport(QWidget *parent = nullptr);
    ~Viewport() override;

    using Bodies = std::vector<std::shared_ptr<const render::Ready>>;
    void show_bodies(const Bodies &bodies) { show_bodies(bodies, bodies); }
    void show_bodies(const Bodies &visible, const Bodies &selectable);
    void set_collecting(bool on) { collecting_ = on; } // every click adds to the selection, or removes from it
    void set_look(const Look &look);
    void set_mouse(Mouse mouse) { mouse_ = mouse; }
    void look_from(const std::string &view);
    void set_section(const std::optional<render::Section> &section);
    void set_overlay(render::Overlay overlay);
    void set_heat(bool on); // see render::View
    void point_out(const std::function<bool(const std::string &face)> &which);
    void finish_recording() { view_->finish_recording(); }
    void fit();
    void clear_selection();
    std::vector<render::Picked> selection() const { return view_->selection(); }
    std::vector<render::Picked> under_mouse() const { return view_->under_mouse(); }
    Vec3 clicked() const { return view_->clicked(); }
    QString graphics() const { return graphics_; }
    const QString &problem() const { return problem_; } // why the view can't be drawn, or empty
    QPointF on_screen(const Vec3 &point) const; // in the coordinates of the widget
    double last_ms() const { return last_ms_; } // time for the last picture
    void wait_for_graphics(bool on) { wait_ = on; } // for measuring: "last_ms" includes the work of the graphics card
    int pictures() const { return pictures_; }  // drawn so far
    // For measuring: draws one picture without showing it, and returns its milliseconds including the work of the graphics card. While
    // pictures are on their way to the screen, the system makes programs wait for the screen's rhythm, and that wait would be measured, too.
    double time_picture();
    bool expects_picture() const { return since_ != 0; } // the last movement of the mouse changed something

    std::function<void(bool added)> on_selection; // "added" if the user held Shift or Ctrl
    std::function<void(const QString &)> on_problem; // the view can't be drawn; says why

    static QSurfaceFormat format(); // for the whole program, before the first window

protected:
    void initializeGL() override;
    void resizeGL(int, int) override {}
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    enum class Drag { None, Click, Turn, Move, Zoom };
    Drag drag_for(const QMouseEvent &event) const;
    QPoint pixel(QPointF position) const { return (position * devicePixelRatioF()).toPoint(); }
    template <class F> void change(F &&what); // with the graphics ready for it, then draws again
    void fail(const char *text);
    // The next picture shows the answer to this. If several movements of the mouse lead to one picture, the first one counts.
    void expect(perf::Action action, std::uint64_t since) { if (since_ == 0) action_ = action, since_ = since; }

    std::unique_ptr<QWindow> helper_; // never shown, see render::View::start
    std::unique_ptr<render::View> view_;
    Mouse mouse_ = Mouse::Standard;
    Drag drag_ = Drag::None;
    QPoint start_, last_;
    QString graphics_, problem_;
    perf::Action action_ = perf::Action::LightUp;
    std::uint64_t since_ = 0; // 0: nobody waits for a picture
    double last_ms_ = 0;
    int pictures_ = 0;
    bool collecting_ = false, started_ = false, failed_ = false, wait_ = false;
};

} // namespace cad::gui
