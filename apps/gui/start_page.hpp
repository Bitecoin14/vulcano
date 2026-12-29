// SPDX-License-Identifier: LGPL-2.1-or-later
// What the window shows before a part is open: new, open, recent files with pictures, examples, and one question about the mouse.
#pragma once
#include <QWidget>

#include <functional>

class QGridLayout;
class QLabel;

namespace cad::gui {

// The names of the mouse controls, as they are stored in the settings.
struct MouseChoice {
    const char *name, *text, *help;
};
inline constexpr MouseChoice kMouseChoices[] = {
    {"standard", "None of them", "Middle or right button turns, with Shift it moves. The wheel zooms."},
    {"fusion", "Fusion", "Middle button moves, with Shift it turns. The wheel zooms."},
    {"solidworks", "SOLIDWORKS", "Middle button turns, with Ctrl it moves, with Shift it zooms."},
    {"freecad", "FreeCAD", "Middle button moves, together with another button it turns. The wheel zooms."},
};

class StartPage : public QWidget {
public:
    StartPage();
    void show_recent(const QStringList &files);
    void show_question(bool show);
    void show_lost(bool show, std::size_t steps);

    std::function<void()> on_new, on_open;
    std::function<void(bool yes)> on_recover;
    std::function<void(const QString &)> on_file, on_example, on_mouse;

private:
    QGridLayout *recent_ = nullptr;
    QLabel *recent_title_ = nullptr;
    QWidget *question_ = nullptr, *lost_ = nullptr;
    QLabel *lost_text_ = nullptr;
};

} // namespace cad::gui
