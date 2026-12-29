// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Qt calls initializeGL once and paintGL whenever a picture is needed. All other functions make the graphics context current, call
// render::View, and ask Qt for a new picture. If the graphics fail, the rest of the program goes on without the 3D view.
#include "viewport.hpp"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSurfaceFormat>
#include <QWheelEvent>

namespace cad::gui {

QSurfaceFormat Viewport::format() {
    QSurfaceFormat f;
    f.setVersion(3, 3);
    f.setProfile(QSurfaceFormat::CompatibilityProfile); // see render::View::start
    f.setOption(QSurfaceFormat::DeprecatedFunctions); // otherwise Qt asks for the strict mode all the same
    f.setDepthBufferSize(24), f.setStencilBufferSize(8);
    return f;
}

static void *display() {
#ifdef __linux__
    if (const auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) return x11->display();
#endif
    return nullptr;
}

Viewport::Viewport(QWidget *parent) : QOpenGLWidget(parent), view_(std::make_unique<render::View>(display())) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
#ifdef __linux__
    helper_ = std::make_unique<QWindow>();
    helper_->setSurfaceType(QSurface::OpenGLSurface);
    helper_->setFormat(format());
    helper_->resize(16, 16);
    helper_->create();
#endif
}

Viewport::~Viewport() {
    makeCurrent(); // what the graphics card holds can only be freed like this
    view_.reset();
    doneCurrent();
}

void Viewport::fail(const char *text) {
    if (failed_) return;
    failed_ = true, problem_ = QString::fromUtf8(text);
    if (on_problem) on_problem(problem_);
}

template <class F> void Viewport::change(F &&what) {
    if (failed_) return;
    try {
        if (started_) makeCurrent();
        what();
        if (started_) doneCurrent();
    } catch (const std::exception &error) {
        fail(error.what());
    }
    update();
}

void Viewport::initializeGL() {
    try {
        view_->set_scale(devicePixelRatioF());
        const QSize size = this->size() * devicePixelRatioF();
        view_->start(std::max(size.width(), 1), std::max(size.height(), 1), helper_ ? static_cast<std::uintptr_t>(helper_->winId()) : 0);
        graphics_ = QString::fromStdString(view_->graphics());
        started_ = true;
    } catch (const std::exception &error) {
        fail(error.what());
    }
}

void Viewport::paintGL() {
    if (failed_ || !started_) return;
    try {
        QElapsedTimer time;
        time.start();
        view_->set_scale(devicePixelRatioF());
        const QSize size = this->size() * devicePixelRatioF();
        view_->draw(std::max(size.width(), 1), std::max(size.height(), 1));
        if (wait_) context()->functions()->glFinish();
        last_ms_ = static_cast<double>(time.nsecsElapsed()) / 1e6;
        ++pictures_;
        if (since_) perf::Reactions::instance().count(action_, perf::now_ns() - since_), since_ = 0;
    } catch (const std::exception &error) {
        fail(error.what());
    }
}

double Viewport::time_picture() {
    const bool before = wait_;
    wait_ = true;
    makeCurrent();
    paintGL();
    doneCurrent();
    wait_ = before;
    return last_ms_;
}

void Viewport::show_bodies(const Bodies &visible, const Bodies &selectable) {
    change([&] { view_->show(visible, selectable); });
}
void Viewport::set_look(const Look &look) {
    change([&] { view_->set_colours(view_colours(look)); });
}
void Viewport::look_from(const std::string &from) {
    change([&] { view_->look(from); });
}
void Viewport::set_section(const std::optional<render::Section> &section) {
    change([&] { view_->set_section(section); });
}
void Viewport::set_overlay(render::Overlay overlay) {
    change([&] { view_->set_overlay(std::move(overlay)); });
}
void Viewport::set_heat(bool on) {
    change([&] { view_->set_heat(on); });
}
void Viewport::point_out(const std::function<bool(const std::string &)> &which) {
    change([&] { view_->point_out(which); });
}
QPointF Viewport::on_screen(const Vec3 &point) const {
    const auto p = view_->on_screen(point);
    return QPointF(p[0], p[1]) / devicePixelRatioF();
}
void Viewport::fit() { view_->fit(), update(); }
void Viewport::clear_selection() {
    change([&] { view_->clear_selection(); });
    if (on_selection) on_selection(false);
}

Viewport::Drag Viewport::drag_for(const QMouseEvent &e) const {
    const bool shift = e.modifiers() & Qt::ShiftModifier, control = e.modifiers() & Qt::ControlModifier;
    if (e.button() == Qt::LeftButton) return Drag::Click;
    if (e.button() == Qt::RightButton) return shift ? Drag::Move : Drag::Turn; // always works, for touchpads
    if (e.button() != Qt::MiddleButton) return Drag::None;
    switch (mouse_) {
    case Mouse::Fusion: return shift ? Drag::Turn : Drag::Move;
    case Mouse::SolidWorks: return control ? Drag::Move : shift ? Drag::Zoom : Drag::Turn;
    case Mouse::FreeCad: return Drag::Move; // turns while another button is held as well, see mousePressEvent
    default: return shift ? Drag::Move : Drag::Turn;
    }
}

void Viewport::mousePressEvent(QMouseEvent *e) {
    start_ = last_ = pixel(e->position());
    drag_ = drag_for(*e);
    if (mouse_ == Mouse::FreeCad && (e->buttons() & Qt::MiddleButton) && e->button() != Qt::MiddleButton) drag_ = Drag::Turn;
    if (drag_ == Drag::Turn) view_->begin_turn(start_.x(), start_.y());
}

void Viewport::mouseMoveEvent(QMouseEvent *e) {
    const std::uint64_t now = perf::now_ns();
    const QPoint p = pixel(e->position());
    if (p == last_ || failed_) return;
    if (drag_ == Drag::Turn) expect(perf::Action::TurnView, now), view_->turn(p.x(), p.y()), update();
    else if (drag_ == Drag::Move) expect(perf::Action::MoveView, now), view_->move(p.x() - last_.x(), p.y() - last_.y()), update();
    else if (drag_ == Drag::Zoom) expect(perf::Action::Zoom, now), view_->zoom(start_.x(), start_.y(), (last_.y() - p.y()) / 40.0), update();
    else if (drag_ == Drag::None && started_) {
        makeCurrent();
        const bool changed = view_->hover(p.x(), p.y());
        doneCurrent();
        if (changed) expect(perf::Action::LightUp, now), update(); // moving over the same face draws nothing
    }
    last_ = p;
}

void Viewport::mouseReleaseEvent(QMouseEvent *e) {
    const QPoint p = pixel(e->position());
    const bool click = drag_ == Drag::Click && (p - start_).manhattanLength() < 6 * devicePixelRatioF();
    drag_ = Drag::None;
    if (!click || !started_ || failed_) return;
    const bool add = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
    bool selected = false;
    expect(perf::Action::Select, perf::now_ns());
    change([&] { selected = view_->click(p.x(), p.y(), add || collecting_); });
    if (selected && on_selection) on_selection(add);
}

void Viewport::wheelEvent(QWheelEvent *e) {
    expect(perf::Action::Zoom, perf::now_ns());
    const QPoint p = pixel(e->position());
    view_->zoom(p.x(), p.y(), e->angleDelta().y() / 120.0);
    update();
}

void Viewport::leaveEvent(QEvent *) {
    if (!started_ || failed_) return;
    makeCurrent();
    const bool changed = view_->leave();
    doneCurrent();
    if (changed) update();
}

} // namespace cad::gui
