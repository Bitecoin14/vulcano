// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The main window (docs/plan/UI.md): toolbar, model tree, 3D view, panel and status line. It has no modelling logic of its own; it sends
// the same commands as scripts and AI programs.
#pragma once
#include "heat_panel.hpp"
#include "look.hpp"
#include "panel.hpp"
#include "start_page.hpp"
#include "viewport.hpp"
#include "work.hpp"

#include <QMap>
#include <QSettings>
#include <QTreeWidget>
#include <QWidget>

class QSplitter;
class QStackedWidget;
class QToolButton;

namespace cad::gui {

class Window : public QWidget {
public:
    explicit Window(const QString &folder); // for the settings, and for recovery after a crash
    ~Window() override;

    void open(const std::filesystem::path &path);
    void open_example(const QString &name);
    void start_new();
    void recover();
    void find_lost();
    void save(const std::filesystem::path &path, std::function<void()> then = {});
    void export_to(const std::filesystem::path &path);
    void start_tool(const std::string &command); // opens its panel
    void edit(const std::string &name);          // a feature, parameter or design check
    void run(const Json &commands, std::function<void()> then = {}, perf::Action action = perf::Action::Change);
    void confirm(); // OK in the panel
    void cancel();
    void set_dark(bool dark);
    void show_heat(bool on); // the heatmaps at the bottom
    void save_times(const std::filesystem::path &path);

    // For tests.
    bool busy() const { return work_.busy(); }
    const Snapshot &model() const { return *model_; }
    Viewport &viewport() { return *viewport_; }
    Panel &panel() { return *panel_; }
    QTreeWidget &tree() { return *tree_; }
    HeatPanel *heat() { return heat_ && !heat_->isHidden() ? heat_ : nullptr; } // null while it is closed
    QString hint() const;
    bool on_start_page() const;
    const Look &colours() const { return look_; }

    std::function<bool()> ask_to_discard; // tests answer without a dialog

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void build_bar();
    void build_menu();
    void show_model(const std::shared_ptr<const Snapshot> &snapshot);
    void fill_tree();
    void fill_heat(bool measure_again = false);
    // Counts how long the user waited, once everything that is waiting to be painted is painted.
    void answered(perf::Action action, std::uint64_t since);
    void apply_answer(const Answer &answer, bool new_part);
    void picked(bool added);
    void preview();
    void say(const QString &text, bool problem = false); // the left side of the status line
    void say_next_step();
    void show_suggestions();
    void place_floating();
    void delete_selected();
    void tree_menu(QPoint position);
    void remember(const std::filesystem::path &path);
    void ask_open();
    void ask_save(bool new_name, std::function<void()> then = {});
    void ask_export();
    void ask_import();
    void set_mouse(const QString &name);
    // Calls "then" at once, or after the user has saved or given up the changes.
    void unless_unsaved(std::function<void()> then);
    QToolButton *tool(const QString &icon, const QString &text, const QString &help, std::function<void()> action);

    QSettings settings_;
    Look look_;
    QWidget *bar_ = nullptr, *status_ = nullptr;
    QStackedWidget *middle_ = nullptr;
    QSplitter *down_ = nullptr;     // the part above, the heatmaps below
    HeatPanel *heat_ = nullptr;     // null until somebody wants to see it
    StartPage *start_ = nullptr;
    Viewport *viewport_ = nullptr;
    Panel *panel_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QWidget *suggestions_ = nullptr, *view_buttons_ = nullptr;
    QLabel *hint_ = nullptr, *selected_ = nullptr, *no_view_ = nullptr;
    QToolButton *memory_ = nullptr, *undo_ = nullptr, *redo_ = nullptr, *menu_ = nullptr;
    std::vector<QToolButton *> model_tools_; // only work with an open part

    std::shared_ptr<const Snapshot> model_;
    std::filesystem::path lost_; // steps from a window that stopped unexpectedly
    bool previewing_ = false, closing_ = false;
    QPoint click_;
    int measured_ = 0; // counts selections, so that only the newest measurement is shown
    Work work_;        // last: its thread ends first
};

} // namespace cad::gui
