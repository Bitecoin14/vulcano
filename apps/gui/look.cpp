// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Colours, the style of all controls, and the icons. An icon is a few lines on a grid, drawn when it is needed, so it is sharp at
// every size and always has the right colour.
#include "look.hpp"

#include <QApplication>
#include <QIconEngine>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>

#include <algorithm>
#include <cmath>

namespace cad::gui {
namespace {

// Lines in a square of 20 x 20, written like the paths of SVG files. Drawn for this program.
const QMap<QString, const char *> &paths() {
    static const QMap<QString, const char *> all{
        {"menu", "M3 5h14M3 10h14M3 15h14"},
        {"undo", "M7 4L3 8l4 4M3 8h9a4.5 4.5 0 0 1 0 9h-3"},
        {"redo", "M13 4l4 4-4 4M17 8H8a4.5 4.5 0 0 0 0 9h3"},
        {"sketch", "M3 17l1-4L14 3l3 3L7 16z"},
        {"extrude", "M3 13l7 4 7-4-7-3zM10 10V3M7 6l3-3 3 3"},
        {"revolve", "M10 2v16M13 5c5 1 5 9 0 10M13 15l2-3M13 15l3 1"},
        {"hole", "M4 7a6 3 0 0 1 12 0a6 3 0 0 1-12 0M4 7v7c0 4 12 4 12 0V7"},
        {"fillet", "M3 17V10c0-4 3-7 7-7h7M3 3h3M3 3v3"},
        {"chamfer", "M3 17V10l7-7h7"},
        {"combine", "M2.5 10a5 5 0 0 1 10 0a5 5 0 0 1-10 0M7.5 10a5 5 0 0 1 10 0a5 5 0 0 1-10 0"},
        {"more", "M4.4 10h1.2M9.4 10h1.2M14.4 10h1.2M4.4 10.8h1.2M9.4 10.8h1.2M14.4 10.8h1.2"},
        {"search", "M3.5 9a5.5 5.5 0 0 1 11 0a5.5 5.5 0 0 1-11 0M13 13l4 4"},
        {"parameter", "M12 4c-3-1-4 1-4 4v5c0 3-1 4-4 3M5 9h7"},
        {"measure", "M2 13L13 2l5 5L7 18zM6 9l2 2M9 6l2 2"},
        {"box", "M3 6l7-3 7 3v8l-7 3-7-3zM3 6l7 3 7-3M10 9v8"},
        {"cylinder", "M4 5a6 2.4 0 0 1 12 0a6 2.4 0 0 1-12 0M4 5v10a6 2.4 0 0 0 12 0V5"},
        {"cone", "M10 3L4 15a6 2.4 0 0 0 12 0z"},
        {"sphere", "M3 10a7 7 0 0 1 14 0a7 7 0 0 1-14 0M3 10a7 2.6 0 0 0 14 0"},
        {"torus", "M2 10a8 5 0 0 1 16 0a8 5 0 0 1-16 0M7 9.5a3 1.4 0 0 0 6 0"},
        {"import", "M10 3v9M6.5 8.5L10 12l3.5-3.5M3 13v4h14v-4"},
        {"export", "M10 12V3M6.5 6.5L10 3l3.5 3.5M3 13v4h14v-4"},
        {"body", "M3 6l7-3 7 3v8l-7 3-7-3z"},
        {"check", "M4 10.5l4 4 8-9"},
        {"problem", "M10 3l8 14H2zM10 8v4.4M10 14.2v.8"},
        {"home", "M3 10l7-7 7 7M5 8.5V17h10V8.5"},
        {"fit", "M3 7V3h4M13 3h4v4M17 13v4h-4M7 17H3v-4M7 7h6v6H7z"},
        {"new", "M5 2.5h7l3.5 3.5v11.500H5zM12 2.500V6h3.500M10 9v5M7.500 11.500h5"},
        {"open", "M2.500 16V4.500h5l2 2h8V16zM2.500 9h15"},
        {"save", "M3.500 3.500h10l3 3v10h-13zM6.500 3.500v4h6v-4M6.500 16.500v-5h7v5"},
        {"close", "M5 5l10 10M15 5L5 15"},
        {"heat", "M3 3h6v6H3zM11 3h6v6h-6zM3 11h6v6H3zM11 11h6v6h-6zM13 13h2v2h-2z"},
    };
    return all;
}

void arc_to(QPainterPath &path, double rx, double ry, bool large, bool sweep, QPointF to) {
    const QPointF from = path.currentPosition();
    if (from == to) return;
    // The centre form of the arc, from the notes on arcs in the SVG specification. No turned ellipses.
    const double x = (from.x() - to.x()) / 2, y = (from.y() - to.y()) / 2;
    const double fit = x * x / (rx * rx) + y * y / (ry * ry);
    if (fit > 1) rx *= std::sqrt(fit), ry *= std::sqrt(fit);
    const double rest = std::max(0.0, (rx * rx * ry * ry - rx * rx * y * y - ry * ry * x * x) / (rx * rx * y * y + ry * ry * x * x));
    const double k = (large == sweep ? -1 : 1) * std::sqrt(rest), cx = k * rx * y / ry, cy = -k * ry * x / rx;
    const QPointF centre(cx + (from.x() + to.x()) / 2, cy + (from.y() + to.y()) / 2);
    const double pi = std::acos(-1.0), start = std::atan2((y - cy) / ry, (x - cx) / rx), end = std::atan2((-y - cy) / ry, (-x - cx) / rx);
    double turn = end - start;
    if (sweep && turn < 0) turn += 2 * pi;
    if (!sweep && turn > 0) turn -= 2 * pi;
    path.arcTo(QRectF(centre.x() - rx, centre.y() - ry, 2 * rx, 2 * ry), -start * 180 / pi, -turn * 180 / pi);
}

// Reads the path of an icon, written as in an SVG file: M, L, H, V, C, A and Z. Small letters mean positions relative to the last
// one.
QPainterPath parse(const char *text) {
    QPainterPath path;
    const char *p = text;
    char command = 0;
    const auto number = [&] {
        while (*p == ' ' || *p == ',') ++p;
        const char *start = p;
        if (*p == '-') ++p;
        for (bool point = false; (*p >= '0' && *p <= '9') || (*p == '.' && !point); ++p) point = point || *p == '.';
        return QByteArray(start, p - start).toDouble();
    };
    while (*p) {
        while (*p == ' ') ++p;
        if (std::isalpha(static_cast<unsigned char>(*p))) command = *p++;
        if (!command) break;
        const bool relative = std::islower(static_cast<unsigned char>(command));
        const QPointF at = path.currentPosition(), base = relative ? at : QPointF();
        const auto point = [&] {
            const double x = number();
            return base + QPointF(x, number());
        };
        switch (std::toupper(static_cast<unsigned char>(command))) {
        case 'M': path.moveTo(point()), command = relative ? 'l' : 'L'; break;
        case 'L': path.lineTo(point()); break;
        case 'H': path.lineTo(base.x() + number(), at.y()); break;
        case 'V': path.lineTo(at.x(), base.y() + number()); break;
        case 'C': {
            const QPointF a = point(), b = point();
            path.cubicTo(a, b, point());
            break;
        }
        case 'A': {
            const double rx = number(), ry = number();
            number();
            const bool large = number() != 0, sweep = number() != 0;
            arc_to(path, rx, ry, large, sweep, point());
            break;
        }
        case 'Z': path.closeSubpath(), command = 0; break;
        default: return path;
        }
    }
    return path;
}

class Drawn : public QIconEngine {
public:
    explicit Drawn(const char *text) : path_(parse(text)) {}
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.topLeft());
        painter->scale(rect.width() / 20.0, rect.height() / 20.0);
        painter->setPen(QPen(QApplication::palette().color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active, QPalette::ButtonText), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->drawPath(path_);
        painter->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap out(size);
        out.fill(Qt::transparent);
        QPainter painter(&out);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return out;
    }
    QIconEngine *clone() const override { return new Drawn(*this); }

private:
    QPainterPath path_;
};

render::Colour plain(const QColor &c) { return {c.redF(), c.greenF(), c.blueF()}; }

} // namespace

Look look(bool dark) {
    if (dark) return {true, "#23282c", "#2c3237", "#eceff1", "#a7b1b8", "#3d454b", "#363e44", "#f08a3c", "#1a1e21", "#ff8a80", "#1a1e21", "#7f94a3", "#0d1012",
                      {"#0e3d7e", "#1757ac", "#2370cd", "#338ced", "#6aabf1", "#9dc8f7", "#cce3fd"}};
    return {false, "#f7f8f8", "#ffffff", "#1d2226", "#5a646b", "#d5dadd", "#e6eaec", "#b8510a", "#ffffff", "#b3201f", "#e9edef", "#a9bac6", "#26323b",
            {"#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#1757ac", "#0e3d7e"}};
}

void apply(const Look &l) {
    QPalette p;
    const auto set = [&](QPalette::ColorRole role, const QColor &c) { p.setColor(role, c); };
    set(QPalette::Window, l.back), set(QPalette::Base, l.raised), set(QPalette::AlternateBase, l.back), set(QPalette::Button, l.raised), set(QPalette::ToolTipBase, l.raised);
    set(QPalette::WindowText, l.ink), set(QPalette::Text, l.ink), set(QPalette::ButtonText, l.ink), set(QPalette::ToolTipText, l.ink);
    set(QPalette::PlaceholderText, l.faint), set(QPalette::Highlight, l.accent), set(QPalette::HighlightedText, l.on_accent), set(QPalette::Mid, l.line), set(QPalette::Link, l.accent);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, role, l.faint);
    QApplication::setPalette(p);
    QString style = R"(
* { outline: none }
QToolTip { background: @raised; color: @ink; border: 1px solid @line; padding: 5px }
#bar, #status { background: @raised }
#bar { border-bottom: 1px solid @line }
#status { border-top: 1px solid @line }
#side { background: @back; border-right: 1px solid @line }
#panel { background: @back; border-left: 1px solid @line }
#heat { background: @back; border-top: 1px solid @line }
QHeaderView { background: @back; border: 0 }
QHeaderView::section { background: @back; color: @faint; border: 0; border-bottom: 1px solid @line; padding: 4px 8px }
#left { background: @raised; border-right: 1px solid @line }
#title { font-weight: 600; font-size: 14px }
#heading { font-weight: 600; font-size: 15px }
#faint { color: @faint }
#error { color: @error; font-weight: 600 }
QToolButton { border: 0; border-radius: 5px; padding: 5px 8px; min-height: 22px; background: transparent }
QToolButton:hover, QToolButton:focus { background: @hover }
QToolButton:checked { background: @hover; border-bottom: 2px solid @accent }
QToolButton::menu-indicator { image: none }
QPushButton { border: 1px solid @line; border-radius: 5px; padding: 6px 14px; min-height: 18px; background: @raised }
QPushButton:hover { background: @hover }
QPushButton:focus { border: 1px solid @accent }
QPushButton:checked { border: 2px solid @accent; padding: 5px 13px }
QPushButton#ok { background: @ink; color: @raised; font-weight: 600; border: 1px solid @ink }
QPushButton#ok:hover, QPushButton#ok:focus { background: @accent; color: @onaccent; border: 1px solid @accent }
QPushButton#ok:disabled { background: @line; color: @faint; border: 1px solid @line }
QLineEdit { border: 1px solid @line; border-radius: 4px; padding: 5px 7px; min-height: 18px; background: @raised; selection-background-color: @accent; selection-color: @onaccent }
QLineEdit:focus { border: 2px solid @accent; padding: 4px 6px }
QComboBox { min-height: 28px }
QTreeWidget { border: 0; background: @back }
QTreeWidget::item { padding: 5px 4px; border-radius: 4px }
QTreeWidget::item:hover { background: @hover }
QTreeWidget::item:selected { background: @hover; color: @ink }
QMenu { background: @raised; border: 1px solid @line; padding: 5px }
QMenu::item { padding: 7px 26px 7px 10px; border-radius: 4px }
QMenu::item:selected { background: @hover }
QMenu::item:disabled { color: @faint }
QMenu::separator { height: 1px; background: @line; margin: 5px 8px }
#float { background: @raised; border: 1px solid @line; border-radius: 6px }
#card { background: @raised; border: 1px solid @line; border-radius: 6px; padding: 0; min-height: 130px }
#card:hover, #card:focus { border: 1px solid @accent }
QScrollArea { border: 0; background: transparent }
QScrollBar:vertical { background: transparent; width: 10px }
QScrollBar::handle:vertical { background: @line; border-radius: 4px; min-height: 28px }
QScrollBar::add-line, QScrollBar::sub-line { height: 0 }
QSplitter::handle { background: @line }
)";
    for (const auto &[key, colour] : {std::pair{"@raised", l.raised}, {"@back", l.back}, {"@ink", l.ink}, {"@faint", l.faint}, {"@line", l.line}, {"@hover", l.hover}, {"@accent", l.accent}, {"@onaccent", l.on_accent}, {"@error", l.error}})
        style.replace(key, colour.name());
    qApp->setStyleSheet(style);
}

render::ViewColours view_colours(const Look &l) {
    const QColor selected = l.accent, hover = l.dark ? QColor("#ffc48f") : QColor("#e39a63");
    render::ViewColours out{plain(l.view), plain(l.body), plain(l.edge), plain(hover), plain(selected), plain(l.raised), plain(l.ink)};
    std::transform(l.heat.begin(), l.heat.end(), out.heat.begin(), [](const QColor &c) { return plain(c); });
    return out;
}

double contrast(const QColor &a, const QColor &b) {
    const auto light = [](const QColor &c) {
        const auto part = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
    };
    const double x = light(a) + 0.05, y = light(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}

QColor on(const QColor &back) { return contrast(back, Qt::black) >= contrast(back, Qt::white) ? Qt::black : Qt::white; }

QIcon icon(const QString &name) {
    const auto it = paths().find(name);
    return it == paths().end() ? QIcon() : QIcon(new Drawn(*it));
}
QStringList icon_names() { return paths().keys(); }

} // namespace cad::gui
