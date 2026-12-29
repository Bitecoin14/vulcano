// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Step 0 of M3.1, questions 1 and 5, in the real 3D view:
//  1. Who should draw a sketch over the model: Qt, on a transparent layer, or OCCT? 200 shapes and 100 symbols, in one picture. Qt turned
//     out to be too slow and to need too much memory, so only OCCT decides whether this test passes.
//  5. What does it cost to cut the view open, and to fill the cut? The filled area is also compared with a formula.
//
// window_layer [folder for pictures] [width height]
// The size is in points. With QT_SCALE_FACTOR=2 every point has four pixels, as on a sharp screen.
#include "geometry.hpp"
#include "look.hpp"
#include "perf.hpp"
#include "process.hpp"
#include "viewport.hpp"

#include <QApplication>
#include <QImage>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace cad;

namespace {

double ms_since(std::uint64_t start) { return static_cast<double>(perf::now_ns() - start) / 1e6; }
double at(std::vector<double> v, double share) {
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<std::size_t>(share * static_cast<double>(v.size())))];
}

// A drawing as it would lie over the model.
class Layer : public QWidget {
public:
    explicit Layer(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void fill(int shapes, int symbols) {
        std::mt19937 dice(3);
        const auto random = [&](double most) { return most * dice() / 4294967295.0; };
        for (int i = 0; i < shapes; ++i) {
            QPainterPath p;
            const QPointF c(random(width()), random(height()));
            const double r = 20 + random(120);
            if (i % 3 == 0) p.addEllipse(c, r, r);
            else if (i % 3 == 1) p.arcMoveTo(c.x() - r, c.y() - r, 2 * r, 2 * r, 30), p.arcTo(c.x() - r, c.y() - r, 2 * r, 2 * r, 30, 200);
            else p.moveTo(c), p.lineTo(c.x() + random(400) - 200, c.y() + random(400) - 200);
            shapes_.push_back({p, p.boundingRect().adjusted(-3, -3, 3, 3)});
        }
        for (int i = 0; i < symbols; ++i) symbols_.push_back(QPointF(random(width() - 60), random(height() - 20)));
    }
    void point_to(QPointF p) { tip_ = p; }
    int painted() const { return painted_; }
    QRect moving() const { return QRectF(centre(), tip_).normalized().adjusted(-24, -24, 24, 24).toAlignedRect(); }

protected:
    void paintEvent(QPaintEvent *e) override {
        ++painted_;
        const auto start = perf::now_ns();
        QPainter p(this);
        draw(p, e->rect());
        p.end();
        painting_ms += ms_since(start);
    }

public:
    double painting_ms = 0; // of all pictures so far, without what Qt and the graphics card do with them
    void draw(QPainter &p, const QRectF &part) const {
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(Qt::NoBrush);
        for (std::size_t i = 0; i < shapes_.size(); ++i) {
            if (!part.intersects(shapes_[i].box)) continue;
            p.setPen(QPen(i % 4 ? QColor(20, 90, 200) : QColor(30, 30, 30), 1.6));
            p.drawPath(shapes_[i].path);
        }
        QFont small = font();
        small.setPixelSize(11);
        p.setFont(small);
        for (std::size_t i = 0; i < symbols_.size(); ++i) {
            const QRectF box(symbols_[i], QSizeF(i % 3 ? 15 : 46, 15));
            if (!part.intersects(box)) continue;
            p.setPen(Qt::NoPen), p.setBrush(QColor(255, 255, 255, 225));
            p.drawRoundedRect(box, 3, 3);
            p.setPen(QPen(QColor(150, 60, 0), 1.4)), p.setBrush(Qt::NoBrush);
            if (i % 3) p.drawLine(box.topLeft() + QPointF(3, 7), box.topLeft() + QPointF(12, 7));
            else p.drawText(box, Qt::AlignCenter, QString::number(12.5 + static_cast<double>(i)));
        }
        p.setPen(QPen(QColor(200, 60, 20), 1.8));
        p.drawLine(centre(), tip_);
        p.drawEllipse(tip_, 5, 5);
    }

private:
    struct Drawn {
        QPainterPath path;
        QRectF box;
    };
    QPointF centre() const { return QPointF(width() / 2.0, height() / 2.0); }
    std::vector<Drawn> shapes_;
    std::vector<QPointF> symbols_;
    QPointF tip_{10, 10};
    int painted_ = 0;
};

// Asks for a picture and waits until it is there. Without counting, a picture that Qt leaves out would look like a very fast one.
template <class F> void wait_for(F &&count) {
    const int before = count();
    const auto start = perf::now_ns();
    while (count() == before) {
        QApplication::processEvents();
        if (ms_since(start) > 5000) std::printf("No picture for 5 s. Is the window covered or the screen locked?\n"), std::exit(1);
    }
}

// A symbol, or a text if there is one, painted once by Qt.
std::shared_ptr<const render::Sign> sign(const QString &text, double scale) {
    const QSize size(text.isEmpty() ? 15 : 46, 15);
    QImage small(size * scale, QImage::Format_RGBA8888);
    small.setDevicePixelRatio(scale), small.fill(Qt::transparent);
    QPainter p(&small);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen), p.setBrush(QColor(255, 255, 255, 225)), p.drawRoundedRect(QRectF(QPointF(), QSizeF(size)), 3, 3);
    p.setPen(QPen(QColor(150, 60, 0), 1.4));
    QFont font = QApplication::font();
    font.setPixelSize(11), p.setFont(font);
    if (text.isEmpty()) p.drawLine(QPointF(3, 7), QPointF(12, 7));
    else p.drawText(QRectF(QPointF(), QSizeF(size)), Qt::AlignCenter, text);
    p.end();
    auto made = std::make_shared<render::Sign>();
    made->width = small.width(), made->height = small.height();
    for (int y = 0; y < small.height(); ++y) made->rgba.insert(made->rgba.end(), small.constScanLine(y), small.constScanLine(y) + small.width() * 4);
    return made;
}

// The same amount of drawing, but drawn by OCCT in the 3D view. "step" moves everything, as when a sketch is dragged.
render::Overlay overlay(int step, const std::shared_ptr<const render::Sign> &symbol, const std::vector<std::shared_ptr<const render::Sign>> &texts) {
    render::Overlay o;
    o.styles = {{{0.08, 0.35, 0.78}, 1.6, false}, {{0.12, 0.12, 0.12}, 1.6, false}, {{0.78, 0.24, 0.08}, 1.8, false}, {{0.5, 0.5, 0.5}, 1.0, true}};
    std::mt19937 dice(3);
    const auto random = [&](double most) { return most * dice() / 4294967295.0; };
    const double moved = 3 * std::sin(step * 0.1);
    for (int i = 0; i < 200; ++i) {
        const Vec3 c{random(100) + moved, random(60), 40};
        const double r = 2 + random(10);
        render::Overlay::Line line{{}, i % 10 == 0 ? 3u : i % 4 ? 0u : 1u};
        if (i % 3 == 2) line.points = {c, {c.x + random(40) - 20, c.y + random(40) - 20, 40}};
        else
            for (int k = 0; k <= 64; ++k) {
                const double a = (i % 3 ? 4.0 : 6.283185307) * k / 64;
                line.points.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a), 40});
            }
        o.lines.push_back(std::move(line));
    }
    o.lines.push_back({{{50, 30, 40}, {50 + 25 * std::cos(step * 0.05), 30 + 25 * std::sin(step * 0.05), 40}}, 2});
    for (int i = 0; i < 100; ++i) {
        const Vec3 p{random(100) + moved, random(60), 40};
        o.marks.push_back({p, i % 3 ? symbol : texts[static_cast<std::size_t>(i / 3)]});
    }
    return o;
}

struct Measured {
    double each, slow; // the average, and the slowest 5%
};
template <class F> Measured measure(int count, F &&picture) {
    for (int i = 0; i < 20; ++i) picture(i);
    std::vector<double> calls;
    const auto all = perf::now_ns();
    for (int i = 0; i < count; ++i) {
        const auto one = perf::now_ns();
        picture(i);
        calls.push_back(ms_since(one));
    }
    return {ms_since(all) / count, at(calls, 0.95)};
}

} // namespace

int main(int argc, char **argv) {
#ifdef __linux__
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
    qputenv("QT_XCB_GL_INTEGRATION", "xcb_glx");
#endif
    QSurfaceFormat format = gui::Viewport::format();
    format.setSwapInterval(0); // the real speed, not that of the screen
    QSurfaceFormat::setDefaultFormat(format);
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    const QString folder = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const QSize size(argc > 3 ? std::atoi(argv[2]) : 1280, argc > 3 ? std::atoi(argv[3]) : 800);

    QWidget window(nullptr, Qt::FramelessWindowHint | Qt::Tool);
    window.setAttribute(Qt::WA_ShowWithoutActivating); // somebody may be working at this computer
    window.setFixedSize(size);
    auto *view = new gui::Viewport(&window);
    view->setGeometry(QRect(QPoint(), size));
    const gui::Look look = gui::look(false);
    view->set_look(look);
    window.show();
    QApplication::processEvents();

    // A block with a hole, whose cut has a known area.
    geometry::Shape block = geometry::cut(geometry::make_box({0, 0, 0}, {100, 60, 40}, "box"), {geometry::make_cylinder({50, 30, -1}, {0, 0, 1}, 30, 42, "hole")}).shape;
    const auto ready = std::make_shared<const render::Ready>("block", block);
    view->show_bodies({ready});
    view->fit();
    view->update();
    for (int i = 0; i < 50; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10);
    if (!view->problem().isEmpty()) return std::printf("The 3D view does not work here: %s\n", qPrintable(view->problem())), 1;
    const double scale = view->devicePixelRatioF();
    std::printf("%s\nPicture: %d x %d pixels, scale %.0f%%, screen with %.0f pictures per second\n\n", qPrintable(view->graphics()), static_cast<int>(size.width() * scale), static_cast<int>(size.height() * scale), scale * 100, view->screen()->refreshRate());
    const bool card = !view->graphics().contains("llvmpipe"); // without a graphics card only the results count, not the times
    bool good = true;
    const auto draw = [&] { view->update(), wait_for([&] { return view->pictures(); }); };
    const auto time_picture = [&] { return view->time_picture(); };

    // Question 5, before the layer lies above the view.
    std::printf("%-44s %10s %12s\n", "Turning, with the graphics card's work", "middle", "slowest 5%");
    std::vector<geometry::Shape> holes;
    for (int i = 0; i < 200; ++i) holes.push_back(geometry::make_cylinder({7.0 + 12 * (i % 20), 7.0 + 12 * (i / 20), -1}, {0, 0, 1}, 6, 12, "hole" + std::to_string(i)));
    const auto plate = std::make_shared<const render::Ready>("plate", geometry::cut(geometry::make_box({0, 0, 0}, {242, 122, 10}, "box"), holes).shape);
    view->wait_for_graphics(true);
    for (const auto &[name, body, middle] : {std::tuple{"block", ready, 30.0}, std::tuple{"plate with 200 holes", plate, 55.0}}) {
        view->show_bodies({body}), view->look_from("iso"), view->fit(), draw();
        for (const int mode : {0, 1, 2}) {
            std::vector<double> ms;
            for (int i = 0; i < 120; ++i) { // the cut moves, as when somebody drags it
                if (mode) view->set_section(render::Section{{0, middle + 10 * std::sin(i * 0.1), 0}, {0, -1, 0}, mode == 2});
                else view->set_section(std::nullopt);
                const double one = time_picture();
                if (i >= 20) ms.push_back(one);
            }
            std::printf("%-44s %7.2f ms %9.2f ms\n", (std::string(name) + (mode == 0 ? ", whole" : mode == 1 ? ", cut" : ", cut and filled")).c_str(), at(ms, 0.5), at(ms, 0.95));
            good &= !card || at(ms, 0.95) < 16;
            if (!folder.isEmpty()) view->grabFramebuffer().save(folder + "/section_" + QString::number(body == plate) + QString::number(mode) + ".png");
        }
        view->set_section(std::nullopt);
    }
    view->show_bodies({ready}), view->set_section(render::Section{{0, 30, 0}, {0, -1, 0}, true}), view->look_from("front"), view->fit(), draw();
    const QImage picture = view->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
    if (!folder.isEmpty()) picture.save(folder + "/section_front.png");
    const QColor cut(static_cast<int>(look.body.red() * 0.7), static_cast<int>(look.body.green() * 0.7), static_cast<int>(look.body.blue() * 0.7));
    long long pixels = 0;
    for (int y = 0; y < picture.height(); ++y)
        for (int x = 0; x < picture.width(); ++x) {
            const QRgb c = picture.pixel(x, y);
            pixels += std::abs(qRed(c) - cut.red()) < 4 && std::abs(qGreen(c) - cut.green()) < 4 && std::abs(qBlue(c) - cut.blue()) < 4;
        }
    const double per_mm = QLineF(view->on_screen({0, 30, 0}), view->on_screen({100, 30, 0})).length() * scale / 100, area = static_cast<double>(pixels) / (per_mm * per_mm);
    std::printf("Filled cut: %.0f mm2 by counting pixels, %.0f mm2 by formula\n", area, 70.0 * 40);
    good &= std::abs(area - 2800) < 0.02 * 2800;
    view->set_section(std::nullopt);

    // Does a sign appear in the right place, in the right size and the right way up? 40 x 10 pixels, red above and blue below.
    {
        auto flag = std::make_shared<render::Sign>();
        flag->width = 40, flag->height = 10;
        for (int y = 0; y < 10; ++y)
            for (int x = 0; x < 40; ++x) flag->rgba.insert(flag->rgba.end(), {static_cast<std::uint8_t>(y < 5 ? 255 : 0), 0, static_cast<std::uint8_t>(y < 5 ? 0 : 255), 255});
        view->set_overlay({{}, {}, {{{20, 0, 20}, flag}}});
        draw();
        const QImage seen = view->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QRect red, blue;
        for (int y = 0; y < seen.height(); ++y)
            for (int x = 0; x < seen.width(); ++x) {
                const QRgb c = seen.pixel(x, y);
                if (qRed(c) > 200 && qBlue(c) < 60) red |= QRect(x, y, 1, 1);
                if (qBlue(c) > 200 && qRed(c) < 60) blue |= QRect(x, y, 1, 1);
            }
        const QPointF want = view->on_screen({20, 0, 20}) * scale, found = QRectF(red | blue).center();
        const auto near = [](double a, double b) { return std::abs(a - b) <= 1.5; };
        const bool right = near(red.width(), 40) && near(blue.width(), 40) && near(red.height(), 5) && near(blue.height(), 5) && red.bottom() < blue.top() + 1 && near(found.x(), want.x()) && near(found.y(), want.y());
        std::printf("Sign of 40 x 10 pixels: %d x %d at (%.1f, %.1f), expected at (%.1f, %.1f), %s\n\n", (red | blue).width(), (red | blue).height(), found.x(), found.y(), want.x(), want.y(), right ? "the right way up" : "WRONG");
        good &= right;
        view->set_overlay({});
    }
    view->look_from("iso"), view->fit(), draw();

    // Question 1.
    view->wait_for_graphics(false);
    { // Loads fonts and so on, which the real window has done long before.
        QImage unused(200, 200, QImage::Format_ARGB32_Premultiplied);
        QPainter p(&unused);
        p.drawText(20, 20, "Ready 123.5");
    }
    const auto plain = measure(200, [&](int) { draw(); });
    const auto megabytes = [] { return static_cast<double>(used_memory()) / 1048576; };
    double before = megabytes();
    std::printf("%-44s %10s %12s\n", "200 shapes and 100 symbols over the model", "middle", "slowest 5%");
    std::printf("%-44s %7.2f ms %9.2f ms\n", "only the 3D view, on the screen", plain.each, plain.slow);

    // Drawn by OCCT.
    const auto symbol = sign("", scale);
    std::vector<std::shared_ptr<const render::Sign>> texts;
    for (int i = 0; i < 34; ++i) texts.push_back(sign(QString::number(12.5 + i, 'f', 2), scale));
    const auto write = [&](int step) { // the few values that change while somebody draws
        for (std::size_t i = 0; i < 4; ++i) texts[i] = sign(QString::number(12.5 + static_cast<double>(i) + step * 0.01, 'f', 2), scale);
        return texts;
    };
    view->look_from("top"), view->fit(), draw();
    view->wait_for_graphics(true);
    const auto timed = [&](auto &&change) {
        std::vector<double> ms;
        for (int i = 0; i < 120; ++i) {
            change(i);
            const double one = time_picture();
            if (i >= 20) ms.push_back(one);
        }
        return at(ms, 0.5);
    };
    const double again = timed([&](int) { view->look_from("top"); }), nothing = timed([](int) {});
    std::printf("Drawing alone: the model %.2f ms, only its stored picture %.2f ms\n", again, nothing);
    const auto without = [&](bool lines, bool marks, bool fresh) {
        return timed([&](int i) {
            render::Overlay o = overlay(i, symbol, fresh ? write(i) : texts);
            if (!lines) o.lines.clear();
            if (!marks) o.marks.clear();
            view->set_overlay(std::move(o));
        });
    };
    const double lines = without(true, false, false), marks = without(false, true, false), fresh = without(false, true, true);
    std::printf("With 201 lines %.2f ms, with 100 signs %.2f ms, with 4 of them new in every picture %.2f ms\n", lines, marks, fresh);
    before = megabytes();
    std::vector<double> making, drawing, both;
    for (int i = 0; i < 220; ++i) {
        const auto start = perf::now_ns();
        view->set_overlay(overlay(i, symbol, texts));
        const double made = ms_since(start);
        const double one = time_picture();
        if (i >= 20) making.push_back(made), drawing.push_back(one), both.push_back(made + one);
    }
    view->wait_for_graphics(false);
    const double over_mb = megabytes() - before;
    std::printf("%-44s %7.2f ms %9.2f ms   (handing over %.2f ms, drawing %.2f ms), %.1f MB\n", "drawn by OCCT, everything moves", at(both, 0.5), at(both, 0.95), at(making, 0.5), at(drawing, 0.5), over_mb);
    const auto over = measure(200, [&](int i) { view->set_overlay(overlay(i, symbol, texts)), draw(); });
    std::printf("%-44s %7.2f ms %9.2f ms\n", "  the same on the screen", over.each, over.slow);
    if (!folder.isEmpty()) view->grabFramebuffer().save(folder + "/overlay.png");
    view->set_overlay({}), draw();
    good &= (!card || at(both, 0.95) < 16) && over_mb < 5;

    // Painted by Qt.
    before = megabytes();
    Layer layer(&window);
    layer.setGeometry(QRect(QPoint(), size));
    layer.fill(200, 100);
    layer.show(), layer.raise();
    for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10);
    const int pictures = view->pictures();
    const auto painted = [&] { return layer.painted(); };
    layer.painting_ms = 0;
    const auto full = measure(200, [&](int) { layer.update(), wait_for(painted); });
    const double painting = layer.painting_ms / 220;
    const auto part = measure(200, [&](int i) {
        const QRect old = layer.moving();
        layer.point_to(QPointF(size.width() / 2.0 + 260 * std::cos(i * 0.05), size.height() / 2.0 + 260 * std::sin(i * 0.05)));
        layer.update(old.united(layer.moving())), wait_for(painted);
    });
    std::printf("%-44s %7.2f ms %9.2f ms   (painting alone %.2f ms)\n", "painted by Qt on the screen, everything moves", full.each, full.slow, painting);
    std::printf("%-44s %7.2f ms %9.2f ms\n", "painted by Qt on the screen, one line moves", part.each, part.slow);
    std::printf("%-44s %7.1f MB. The model was drawn %d times meanwhile\n", "", megabytes() - before, view->pictures() - pictures);
    if (!folder.isEmpty()) window.grab().save(folder + "/layer.png");
    std::printf("\nWindow %s\n", good ? "PASSED" : "FAILED");
    return good ? 0 : 1;
}
