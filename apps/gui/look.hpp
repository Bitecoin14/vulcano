// SPDX-License-Identifier: LGPL-2.1-or-later
// Colours and icons. The colours are those of docs/plan/ui-mockup.html.
#pragma once
#include "view.hpp"

#include <QColor>
#include <QIcon>
#include <QString>

#include <array>

namespace cad::gui {

struct Look {
    bool dark = false;
    QColor back, raised, ink, faint, line, hover, accent, on_accent, error; // of the window
    QColor view, body, edge;                                                // of the 3D view
    std::array<QColor, 7> heat;                                             // heatmaps, from little to much. The same as in perf_report.cpp
};
Look look(bool dark);
void apply(const Look &look); // to the whole program
render::ViewColours view_colours(const Look &look);

// From 1 (the same) to 21 (black on white), as WCAG 2 defines it. Texts need at least 4.5.
double contrast(const QColor &a, const QColor &b);
QColor on(const QColor &back); // black or white, whatever can be read better there. At least 4.5 on every colour

// Drawn in the colour of the text around it, sharp at every size.
QIcon icon(const QString &name);
QStringList icon_names();

} // namespace cad::gui
