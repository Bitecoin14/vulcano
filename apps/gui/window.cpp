// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The order in this file: building the window, the model (new, open, save, show), tools (start, preview, confirm, cancel), files,
// and events. Work does everything that takes time, and calls back with the result.
#include "window.hpp"

#include "describe.hpp"
#include "error.hpp"
#include "process.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleHints>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace cad::gui {
namespace {

constexpr int kKind = Qt::UserRole, kName = Qt::UserRole + 1; // of the rows in the tree
constexpr const char *kOpenFilter = "Parts and files from other programs (*.vpart *.step *.stp *.stl)";

struct Tool {
    const char *command, *icon, *text;
};
constexpr Tool kTools[] = {{"extrude", "extrude", "Extrude"}, {"revolve", "revolve", "Revolve"}, {"hole", "hole", "Hole"}, {"fillet", "fillet", "Fillet"}, {"chamfer", "chamfer", "Chamfer"}, {"combine", "combine", "Combine"}};
constexpr Tool kMore[] = {{"box", "box", "Box"}, {"cylinder", "cylinder", "Cylinder"}, {"cone", "cone", "Cone"}, {"sphere", "sphere", "Sphere"}, {"torus", "torus", "Ring"},
                          {"set_parameter", "parameter", "Parameter"}, {"set_check", "check", "Design check"}, {"part", "body", "Part data"}};

// So that the first preview appears at once. Everything can be changed before confirming.
Json starting_values(const std::string &command) {
    static const Json all = Json::parse(R"({
        "box": {"size": [40, 30, 10], "corner": [0, 0, 0]}, "cylinder": {"diameter": 20, "height": 20, "centre": [0, 0, 0]}, "cone": {"diameter": 20, "height": 20, "centre": [0, 0, 0]},
        "sphere": {"diameter": 20, "centre": [0, 0, 0]}, "torus": {"diameter": 30, "thickness": 6, "centre": [0, 0, 0]}, "hole": {"diameter": 6}, "extrude": {"distance": 10}, "revolve": {"axis": "y_axis"}, "fillet": {"radius": 2}, "chamfer": {"distance": 1}
    })");
    return all.contains(command) ? all[command] : Json::object();
}

QString text(const std::string &s) { return QString::fromStdString(s); }
std::filesystem::path path_of(const QString &file) { return from_utf8(file.toStdString()); }

} // namespace

Window::Window(const QString &folder) : settings_(folder + "/settings.ini", QSettings::IniFormat), model_(std::make_shared<Snapshot>()), work_(this, path_of(folder)) {
    setWindowTitle("Vulcano");
    setAcceptDrops(true);
    setMinimumSize(900, 560);
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    build_bar();
    all->addWidget(bar_);

    middle_ = new QStackedWidget;
    all->addWidget(middle_, 1);
    start_ = new StartPage;
    middle_->addWidget(start_);
    auto *work = new QWidget;
    auto *row = new QHBoxLayout(work);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    auto *split = new QSplitter;
    split->setHandleWidth(1);
    tree_ = new QTreeWidget;
    tree_->setObjectName("side");
    tree_->setHeaderHidden(true);
    tree_->setIndentation(14);
    tree_->setAccessibleName("Model");
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setMinimumWidth(150);
    tree_->setExpandsOnDoubleClick(false);
    viewport_ = new Viewport;
    viewport_->installEventFilter(this);
    split->addWidget(tree_);
    split->addWidget(viewport_);
    split->setStretchFactor(1, 1);
    split->setSizes({210, 1000});
    split->setCollapsible(1, false);
    panel_ = new Panel;
    row->addWidget(split, 1);
    row->addWidget(panel_);
    down_ = new QSplitter(Qt::Vertical);
    down_->setHandleWidth(1);
    down_->addWidget(work);
    down_->setCollapsible(0, false);
    down_->setStretchFactor(0, 1);
    middle_->addWidget(down_);

    status_ = new QWidget;
    status_->setObjectName("status");
    status_->setAttribute(Qt::WA_StyledBackground);
    auto *line = new QHBoxLayout(status_);
    line->setContentsMargins(12, 1, 12, 1);
    line->setSpacing(18);
    line->addWidget(hint_ = new QLabel, 1);
    line->addWidget(selected_ = new QLabel);
    line->addWidget(memory_ = tool("", "", "Memory in use. Click for the heatmaps: what is slow or large", [this] { show_heat(!heat()); }));
    hint_->setTextFormat(Qt::PlainText), selected_->setTextFormat(Qt::PlainText);
    hint_->setMinimumWidth(100);
    memory_->setObjectName("memory");
    memory_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    memory_->setEnabled(false); // until there is a part
    all->addWidget(status_);

    // These lie over the 3D view.
    view_buttons_ = new QWidget(viewport_);
    view_buttons_->setObjectName("float");
    view_buttons_->setAttribute(Qt::WA_StyledBackground);
    auto *views = new QHBoxLayout(view_buttons_);
    views->setContentsMargins(2, 2, 2, 2);
    views->setSpacing(0);
    views->addWidget(tool("home", "", "Show the model from the corner (Home)", [this] { viewport_->look_from("iso"); }));
    views->addWidget(tool("fit", "", "Fit the model into the view (F)", [this] { viewport_->fit(); }));
    suggestions_ = new QWidget(viewport_);
    suggestions_->setObjectName("float");
    suggestions_->setAttribute(Qt::WA_StyledBackground);
    auto *suggested = new QHBoxLayout(suggestions_);
    suggested->setContentsMargins(3, 3, 3, 3);
    suggested->setSpacing(0);
    suggestions_->hide();
    no_view_ = new QLabel(viewport_);
    no_view_->setObjectName("error");
    no_view_->setWordWrap(true);
    no_view_->setMargin(24);
    no_view_->hide();

    start_->on_new = [this] { start_new(); };
    start_->on_open = [this] { ask_open(); };
    start_->on_file = [this](const QString &file) { open(path_of(file)); };
    start_->on_example = [this](const QString &name) { open_example(name); };
    start_->on_mouse = [this](const QString &name) { settings_.setValue("mouse", name), set_mouse(name), start_->show_question(false); };
    start_->on_recover = [this](bool yes) {
        if (yes) return recover();
        work_.discard(lost_);
        find_lost(); // there may be more
    };
    find_lost();
    start_->show_recent(settings_.value("recent").toStringList());
    start_->show_question(!settings_.contains("mouse"));

    viewport_->on_selection = [this](bool added) { picked(added); };
    viewport_->on_problem = [this](const QString &problem) {
        no_view_->setText("The model can't be shown.\n" + problem + "\nEverything else still works: you can open, change, save and export parts.");
        no_view_->setGeometry(viewport_->rect());
        no_view_->show();
    };
    panel_->on_change = [this] { preview(); };
    panel_->on_ok = [this] { confirm(); };
    panel_->on_cancel = [this] { cancel(); };
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        if (!item->data(0, kName).toString().isEmpty()) edit(item->data(0, kName).toString().toStdString());
    });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](QPoint p) { tree_menu(p); });

    const auto key = [this](const QKeySequence &keys, std::function<void()> action) {
        auto *shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, std::move(action));
    };
    key(QKeySequence::New, [this] { unless_unsaved([this] { start_new(); }); });
    key(QKeySequence::Open, [this] { ask_open(); });
    key(QKeySequence::Save, [this] { if (!on_start_page()) ask_save(false); });
    key(QKeySequence::Undo, [this] { if (undo_->isEnabled()) undo_->click(); });
    key(QKeySequence("Ctrl+Y"), [this] { if (redo_->isEnabled()) redo_->click(); });
    key(QKeySequence("Ctrl+Shift+Z"), [this] { if (redo_->isEnabled()) redo_->click(); });
    key(Qt::Key_Escape, [this] { panel_->is_open() ? cancel() : viewport_->clear_selection(); });
    key(Qt::Key_Delete, [this] { delete_selected(); });
    key(Qt::Key_Home, [this] { viewport_->look_from("iso"); });
    key(Qt::Key_F, [this] { viewport_->fit(); });

    set_mouse(settings_.value("mouse", "standard").toString());
    const QString wanted = settings_.value("look", "system").toString();
    set_dark(wanted == "system" ? QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark : wanted == "dark");
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme scheme) {
        if (settings_.value("look", "system") == "system") set_dark(scheme == Qt::ColorScheme::Dark);
    });
    for (QToolButton *b : model_tools_) b->setEnabled(false);
    undo_->setEnabled(false), redo_->setEnabled(false);
    say("Start a new part, or open one.");
}

Window::~Window() = default;

QToolButton *Window::tool(const QString &symbol, const QString &words, const QString &help, std::function<void()> action) {
    auto *b = new QToolButton;
    b->setIcon(icon(symbol));
    b->setIconSize(QSize(20, 20));
    b->setText(words);
    b->setToolTip(help);
    b->setAccessibleName(words.isEmpty() ? help : words);
    b->setToolButtonStyle(words.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    connect(b, &QToolButton::clicked, this, std::move(action));
    return b;
}

void Window::build_bar() {
    bar_ = new QWidget;
    bar_->setObjectName("bar");
    bar_->setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QHBoxLayout(bar_);
    layout->setContentsMargins(8, 5, 8, 5);
    layout->setSpacing(2);
    layout->addWidget(menu_ = tool("menu", "", "Menu", {}));
    menu_->setPopupMode(QToolButton::InstantPopup);
    layout->addWidget(undo_ = tool("undo", "", "Undo (Ctrl+Z)", [this] { cancel(), run({{"cmd", "undo"}}, {}, perf::Action::UndoRedo); }));
    layout->addWidget(redo_ = tool("redo", "", "Redo (Ctrl+Y)", [this] { cancel(), run({{"cmd", "redo"}}, {}, perf::Action::UndoRedo); }));
    layout->addSpacing(12);
    for (const Tool &t : kTools) {
        const std::string command = t.command;
        QToolButton *b = tool(t.icon, t.text, text(find_definition(command)->help), [this, command] { start_tool(command); });
        layout->addWidget(b);
        model_tools_.push_back(b);
    }
    QToolButton *more = tool("more", "More", "Basic shapes, parameters and more", {});
    more->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(more);
    for (const Tool &t : kMore) {
        const std::string command = t.command;
        QAction *a = menu->addAction(icon(t.icon), t.text, this, [this, command] { start_tool(command); });
        a->setToolTip(text(find_definition(command)->help));
        if (command == "torus" || command == "part") menu->addSeparator();
    }
    menu->addAction(icon("import"), "Import STEP or STL...", this, [this] { ask_import(); });
    menu->addAction(icon("heat"), "Heatmaps", this, [this] { show_heat(true); })->setToolTip("Shows which features are slow or large, and how quickly the program answers");
    menu->setToolTipsVisible(true);
    more->setMenu(menu);
    layout->addWidget(more);
    model_tools_.push_back(more);
    layout->addStretch(1);
    build_menu();

}

void Window::build_menu() {
    auto *m = new QMenu(menu_);
    menu_->setMenu(m);
    // Made when it is opened, because it depends on what is open.
    connect(m, &QMenu::aboutToShow, this, [this, m] {
        m->clear();
        const bool part = !on_start_page();
        m->addAction(icon("new"), "New part\tCtrl+N", this, [this] { unless_unsaved([this] { start_new(); }); });
        m->addAction(icon("open"), "Open...\tCtrl+O", this, [this] { ask_open(); });
        QMenu *recent = m->addMenu("Recent");
        for (const QString &file : settings_.value("recent").toStringList())
            if (QFileInfo::exists(file)) recent->addAction(QFileInfo(file).fileName(), this, [this, file] { unless_unsaved([this, file] { open(path_of(file)); }); })->setToolTip(file);
        recent->setToolTipsVisible(true);
        recent->setEnabled(!recent->isEmpty());
        m->addAction(icon("save"), "Save\tCtrl+S", this, [this] { ask_save(false); })->setEnabled(part);
        m->addAction("Save as...", this, [this] { ask_save(true); })->setEnabled(part);
        m->addAction(icon("export"), "Export for other programs or 3D printing...", this, [this] { ask_export(); })->setEnabled(part);
        m->addSeparator();
        QAction *side = m->addAction("Show the model tree", this, [this](bool on) { tree_->setVisible(on); });
        side->setCheckable(true), side->setChecked(!tree_->isHidden());
        QAction *suggest = m->addAction("Suggest tools next to the selection", this, [this](bool on) { settings_.setValue("suggest", on), show_suggestions(); });
        suggest->setCheckable(true), suggest->setChecked(settings_.value("suggest", true).toBool());
        QAction *dark = m->addAction("Dark", this, [this](bool on) { settings_.setValue("look", on ? "dark" : "light"), set_dark(on); });
        dark->setCheckable(true), dark->setChecked(look_.dark);
        QMenu *mouse = m->addMenu("Mouse as in");
        for (const MouseChoice &c : kMouseChoices) {
            QAction *a = mouse->addAction(QString(c.name) == "standard" ? "Vulcano" : c.text, this, [this, name = QString(c.name)] { settings_.setValue("mouse", name), set_mouse(name); });
            a->setCheckable(true), a->setChecked(settings_.value("mouse", "standard").toString() == c.name);
            a->setToolTip(c.help);
        }
        mouse->setToolTipsVisible(true);
        m->addSeparator();
        QAction *about = m->addAction("Graphics: " + (viewport_->graphics().isEmpty() ? QString("not started yet") : viewport_->graphics()));
        about->setEnabled(false);
        m->addAction("Close", this, [this] { close(); });
    });
}

QString Window::hint() const { return hint_->text(); }
bool Window::on_start_page() const { return middle_->currentIndex() == 0; }

void Window::say(const QString &words, bool problem) {
    hint_->setObjectName(problem ? "error" : "");
    hint_->setStyleSheet(problem ? "color: " + look_.error.name() : QString());
    hint_->setText((problem ? QString("Problem: ") : QString()) + QString(words).replace('\n', ' '));
    hint_->setToolTip(words);
}

void Window::say_next_step() {
    if (panel_->is_open()) {
        if (panel_->wants_edges()) return say(panel_->command().is_null() ? "Click the edges, or a face for all its edges." : "Pick more edges, or press Enter.");
        if (panel_->wants_place()) return say(panel_->command().is_null() ? "Click the place on the model, or type it." : "Click another place on the model, or press Enter.");
        return say("Enter confirms, Esc cancels.");
    }
    const auto failed = std::find_if(model_->document.features.begin(), model_->document.features.end(), [](const Feature &f) { return !f.problem.empty(); });
    if (failed != model_->document.features.end()) return say(text(failed->problem) + " Double-click \"" + text(failed->name) + "\" on the left to repair it.", true);
    if (model_->document.features.empty()) return say("The part is empty. Add a box or a cylinder from \"More\", or import a file.");
    say("Click an edge or a face to see what you can do with it.");
}

void Window::set_dark(bool dark) {
    look_ = look(dark);
    apply(look_);
    viewport_->set_look(look_);
    if (heat_) heat_->set_look(look_);
    start_->show_recent(settings_.value("recent").toStringList()); // their pictures contain icons
    place_floating();
}

void Window::set_mouse(const QString &name) {
    viewport_->set_mouse(name == "fusion" ? Mouse::Fusion : name == "solidworks" ? Mouse::SolidWorks : name == "freecad" ? Mouse::FreeCad : Mouse::Standard);
}

// ---- The model

void Window::answered(perf::Action action, std::uint64_t since) {
    // A timer without delay comes after everything that waits, such as painting.
    QTimer::singleShot(0, this, [action, since] { perf::Reactions::instance().count(action, perf::now_ns() - since); });
}

void Window::start_new() {
    work_.start_new([this, since = perf::now_ns()](const Answer &a) { apply_answer(a, true), answered(perf::Action::NewPart, since); });
}

void Window::find_lost() {
    work_.find_lost([this](const std::filesystem::path &file, std::size_t steps) { lost_ = file, start_->show_lost(!file.empty(), steps); });
}

void Window::recover() {
    work_.recover(lost_, [this](const Answer &a) {
        if (a.problem.empty()) lost_.clear(), start_->show_lost(false, 0);
        apply_answer(a, a.problem.empty());
        if (a.problem.empty()) say(text(listed(a.outcome.warnings)) + " Save the part to keep it.");
    });
}

void Window::open(const std::filesystem::path &path) {
    say("Opening " + text(to_utf8(path.filename())) + "...");
    work_.open(path, [this, path, since = perf::now_ns()](const Answer &a) {
        if (a.problem.empty() && !a.snapshot->file.empty()) remember(path);
        apply_answer(a, a.problem.empty());
        answered(perf::Action::OpenFile, since);
    });
}

void Window::open_example(const QString &name) {
    QFile file(":/examples/" + name + ".json");
    if (!file.open(QIODevice::ReadOnly)) return say("The example \"" + name + "\" is missing.", true);
    work_.open_script(file.readAll().toStdString(), [this, since = perf::now_ns()](const Answer &a) { apply_answer(a, a.problem.empty()), answered(perf::Action::OpenFile, since); });
}

void Window::run(const Json &commands, std::function<void()> then, perf::Action action) {
    work_.run(commands, [this, then = std::move(then), action, since = perf::now_ns()](const Answer &a) {
        apply_answer(a, false);
        answered(action, since);
        if (a.problem.empty() && then) then();
    });
}

void Window::save(const std::filesystem::path &path, std::function<void()> then) {
    work_.save(path, [this, path, then = std::move(then), since = perf::now_ns()](const Answer &a) {
        apply_answer(a, false);
        answered(perf::Action::Save, since);
        if (!a.problem.empty()) return;
        remember(path);
        if (a.outcome.warnings.empty()) say("Saved as " + text(to_utf8(path.filename())) + ".");
        if (then) then();
    });
}

void Window::export_to(const std::filesystem::path &path) {
    say("Exporting and checking the file...");
    work_.write_copy(path, [this, path, since = perf::now_ns()](const Answer &a) {
        answered(perf::Action::Export, since);
        if (a.problem.empty()) say("Exported as " + text(to_utf8(path.filename())) + ". The file was read back and has the same geometry.");
        else say(text(a.problem), true);
    });
}

void Window::apply_answer(const Answer &a, bool new_part) {
    if (a.snapshot && (new_part || !on_start_page())) {
        if (new_part) panel_->close_form(), middle_->setCurrentIndex(1), viewport_->clear_selection();
        show_model(a.snapshot);
        if (new_part) viewport_->look_from("iso");
    }
    if (!a.problem.empty()) say(text(a.problem), true);
    else if (!a.outcome.warnings.empty()) say(text(a.outcome.warnings.front()), true);
}

void Window::show_model(const std::shared_ptr<const Snapshot> &snapshot) {
    perf::Zone zone(perf::Subsystem::Interface);
    const bool was_empty = model_->bodies.empty();
    model_ = snapshot;
    previewing_ = false;
    viewport_->show_bodies(model_->bodies);
    if (was_empty) viewport_->fit();
    fill_tree();
    for (QToolButton *b : model_tools_) b->setEnabled(true);
    undo_->setEnabled(model_->can_undo), redo_->setEnabled(model_->can_redo);
    const QString file = model_->file.empty() ? "New part" : text(to_utf8(model_->file.filename()));
    setWindowTitle((model_->unsaved ? "* " : "") + file + " - Vulcano");
    const std::uint64_t bytes = used_memory();
    memory_->setText(bytes ? QString("%1 MB").arg(bytes >> 20) : QString("Heatmaps"));
    memory_->setEnabled(true);
    fill_heat();
    say_next_step();
    picked(false);
}

void Window::show_heat(bool on) {
    if (on_start_page()) return;
    const std::uint64_t since = perf::now_ns();
    if (!on) {
        if (heat_) heat_->hide(), viewport_->set_heat(false), viewport_->point_out({});
        return viewport_->setFocus();
    }
    if (!heat_) {
        heat_ = new HeatPanel(look_);
        heat_->on_close = [this] { show_heat(false); };
        heat_->on_measure = [this] { say("Calculating every feature once more..."), fill_heat(true); };
        heat_->on_save = [this] {
            const QString file = QFileDialog::getSaveFileName(this, "Save as page", settings_.value("folder").toString() + "/times.html", "Page for the browser (*.html)");
            if (!file.isEmpty()) save_times(path_of(file));
        };
        heat_->before_reading = [this] { viewport_->finish_recording(); };
        heat_->on_tab = [this](HeatPanel::Tab tab) { viewport_->set_heat(tab == HeatPanel::Tab::Model); };
        heat_->on_open = [this](const std::string &feature) { edit(feature); };
        heat_->on_point = [this](const std::string &name, bool face) {
            if (name.empty()) viewport_->point_out({});
            else viewport_->point_out([name, face](const std::string &f) { return (face ? f : feature_of(f)) == name; });
        };
        down_->addWidget(heat_);
        down_->setCollapsible(1, false);
        down_->setSizes({height() * 2 / 3, height() / 3});
    }
    heat_->show();
    viewport_->set_heat(heat_->tab() == HeatPanel::Tab::Model);
    fill_heat();
    answered(perf::Action::OpenHeatmaps, since);
}

void Window::fill_heat(bool measure_again) {
    if (!heat()) return;
    work_.costs(measure_again, [this, measure_again](const std::vector<FeatureCost> &costs) {
        if (!heat()) return;
        perf::Zone zone(perf::Subsystem::Interface);
        heat_->set_model(costs, model_->bodies);
        if (measure_again) say_next_step();
    });
}

void Window::save_times(const std::filesystem::path &path) {
    viewport_->finish_recording();
    work_.save_times(path, [this, path](const std::string &problem) {
        if (problem.empty()) say("Saved as " + text(to_utf8(path.filename())) + ". It opens in any browser.");
        else say(text(problem), true);
    });
}

// Made anew after every change, which is fast enough and can't get out of step with the model.
void Window::fill_tree() {
    perf::Zone zone(perf::Subsystem::Interface);
    tree_->clear();
    const auto group = [&](const QString &name) {
        auto *item = new QTreeWidgetItem(tree_, {name});
        item->setFlags(Qt::ItemIsEnabled);
        item->setExpanded(true);
        return item;
    };
    const auto add = [&](QTreeWidgetItem *parent, const QString &words, const char *symbol, const char *kind, const std::string &name, const QString &help) {
        auto *item = new QTreeWidgetItem(parent, {words});
        item->setIcon(0, icon(symbol));
        item->setData(0, kKind, kind), item->setData(0, kName, text(name));
        item->setToolTip(0, help);
        return item;
    };
    const Document &d = model_->document;
    if (!d.parameters.empty()) {
        QTreeWidgetItem *g = group("Parameters");
        for (const Parameter &p : d.parameters) add(g, text(p.name + " = " + p.expression), "parameter", "parameter", p.name, "Double-click to change it");
        g->setExpanded(true);
    }
    QTreeWidgetItem *features = group("Model");
    const QStringList symbols = icon_names();
    for (const Feature &f : d.features) {
        const bool failed = !f.problem.empty();
        const QByteArray symbol = symbols.contains(text(f.type)) ? QByteArray::fromStdString(f.type) : QByteArray("body");
        QTreeWidgetItem *item = add(features, text(f.name) + (failed ? " - can't be made" : ""), failed ? "problem" : symbol.constData(), "feature", f.name,
                                    failed ? text(f.problem) : f.warnings.empty() ? "Double-click to change it" : text(f.warnings.front()));
        if (failed) item->setForeground(0, look_.error);
    }
    features->setExpanded(true);
    if (!d.checks.empty()) {
        QTreeWidgetItem *g = group("Design checks");
        for (const CheckResult &c : model_->checks) {
            QTreeWidgetItem *item = add(g, text(c.name) + (c.good ? "" : " - not met"), c.good ? "check" : "problem", "check", c.name, text(c.text));
            if (!c.good) item->setForeground(0, look_.error);
        }
        g->setExpanded(true);
    }
}

// ---- Tools

void Window::start_tool(const std::string &command) {
    if (on_start_page()) return;
    const Definition *definition = find_definition(command);
    if (!definition) return;
    perf::Zone zone(perf::Subsystem::Interface);
    const std::uint64_t since = perf::now_ns();
    const Document &d = model_->document;
    const bool changes_body = command == "hole" || command == "fillet" || command == "chamfer" || command == "combine";
    if (changes_body && d.bodies().size() < (command == "combine" ? 2u : 1u))
        return say(command == "combine" ? "Combine needs two bodies. A shape becomes its own body with the operation \"new\"." : "There is no body to change yet. Add a box or a cylinder from \"More\" first.", true);
    if ((command == "extrude" || command == "revolve") && std::none_of(d.features.begin(), d.features.end(), [](const Feature &f) { return f.type == "sketch"; }))
        return say("There is no sketch in this part yet. Drawing one in this window comes later; scripts and AI programs can make them already.", true);
    Json values = starting_values(command);
    if (command == "part")
        for (const auto &[key, value] : d.part) values[key] = value;
    if (command == "extrude" || command == "revolve")
        for (const Feature &f : d.features)
            if (f.type == "sketch") values["sketch"] = f.name; // the last one
    if (command == "combine") values["body"] = d.bodies()[0].name, values["tools"] = {d.bodies()[1].name};
    panel_->open(*definition, values, d);
    viewport_->set_collecting(panel_->wants_edges());
    picked(false); // what is selected already is used
    answered(perf::Action::OpenTool, since);
}

void Window::edit(const std::string &name) {
    const Document &d = model_->document;
    if (const Feature *f = d.find(name)) {
        if (f->type == "sketch") return say("Sketches can't be changed in this window yet. Scripts and AI programs can do it already.", true);
        panel_->edit(*find_definition(f->type), name, f->args, d);
        if (!f->problem.empty()) panel_->show_problem(text(f->problem));
    } else if (const auto p = std::find_if(d.parameters.begin(), d.parameters.end(), [&](const Parameter &q) { return q.name == name; }); p != d.parameters.end())
        panel_->edit(*find_definition("set_parameter"), name, {{"name", name}, {"value", p->expression}}, d);
    else if (const auto c = std::find_if(d.checks.begin(), d.checks.end(), [&](const DesignCheck &q) { return q.name == name; }); c != d.checks.end())
        panel_->edit(*find_definition("set_check"), name, c->args, d);
    else return;
    viewport_->set_collecting(panel_->wants_edges());
    viewport_->clear_selection();
}

void Window::confirm() {
    const Json command = panel_->command();
    if (command.is_null()) return;
    work_.run(command, [this, since = perf::now_ns()](const Answer &a) {
        answered(perf::Action::Confirm, since);
        if (!a.problem.empty()) { // stays open, so that it can be corrected
            panel_->show_problem(text(a.problem));
            return;
        }
        panel_->close_form();
        viewport_->set_collecting(false);
        viewport_->clear_selection();
        apply_answer(a, false);
        viewport_->setFocus();
    });
}

void Window::cancel() {
    work_.forget_previews();
    if (!panel_->is_open()) return;
    answered(perf::Action::Cancel, perf::now_ns());
    panel_->close_form();
    viewport_->set_collecting(false);
    if (previewing_) viewport_->show_bodies(model_->bodies);
    previewing_ = false;
    viewport_->clear_selection();
    say_next_step();
    viewport_->setFocus();
}

// Called after every change in the panel. The model itself does not change: Work runs the command on a copy.
void Window::preview() {
    show_suggestions();
    say_next_step();
    const Json command = panel_->command();
    const std::string name = command.is_object() ? command["cmd"].get<std::string>() : "";
    if (command.is_null() || name == "part") {
        work_.forget_previews();
        panel_->show_problem({});
        if (previewing_) viewport_->show_bodies(model_->bodies), previewing_ = false;
        return;
    }
    work_.preview(command, [this, since = perf::now_ns()](const Answer &a) {
        if (!panel_->is_open()) return;
        answered(perf::Action::Preview, since);
        panel_->show_problem(text(a.problem));
        if (!a.problem.empty()) say("Change the values on the right, or press Esc to cancel.");
        const bool shows = a.snapshot != nullptr;
        if (shows || previewing_) viewport_->show_bodies(shows ? a.snapshot->bodies : model_->bodies, model_->bodies);
        previewing_ = shows;
    });
}

// Something was selected in the 3D view. If the panel is waiting for edges or a place, it gets them. Otherwise fitting tools are
// offered.
void Window::picked(bool added) {
    const auto selection = viewport_->selection();
    if (panel_->wants_edges()) panel_->set_picked(selection);
    else if (panel_->wants_place() && !selection.empty()) {
        const render::Picked last = selection.back();
        if (last.kind == render::Picked::Kind::Face) panel_->set_place(viewport_->clicked(), last.normal, added);
        viewport_->clear_selection();
        return;
    }
    show_suggestions();
    const int number = ++measured_;
    if (selection.empty() || selection.size() > 2) return selected_->setText(selection.empty() ? QString() : QString("%1 selected").arg(selection.size()));
    // Measured on the exact shape, in the background.
    work_.measure(selection, [this, number](const QString &words) {
        if (number == measured_) selected_->setText(words);
    });
}

void Window::show_suggestions() {
    const auto selection = viewport_->selection();
    const bool show = !selection.empty() && !panel_->is_open() && settings_.value("suggest", true).toBool();
    suggestions_->setVisible(show);
    if (!show) return;
    QLayout *layout = suggestions_->layout();
    while (QLayoutItem *item = layout->takeAt(0)) {
        item->widget()->hide(), item->widget()->deleteLater();
        delete item;
    }
    const bool edge = std::any_of(selection.begin(), selection.end(), [](const render::Picked &p) { return p.kind == render::Picked::Kind::Edge; });
    std::vector<const Tool *> fitting;
    for (const Tool &t : kTools) {
        const std::string command = t.command;
        if (command == "fillet" || command == "chamfer" || (command == "hole" && !edge && selection.size() == 1 && std::abs(selection[0].normal.x) + std::abs(selection[0].normal.y) + std::abs(selection[0].normal.z) > 0)) fitting.push_back(&t);
    }
    for (const Tool *t : fitting) {
        const std::string command = t->command;
        QToolButton *b = tool(t->icon, t->text, text(find_definition(command)->help), [this, command] { start_tool(command); });
        layout->addWidget(b);
        b->show();
    }
    place_floating();
}

void Window::place_floating() {
    if (!view_buttons_) return;
    view_buttons_->adjustSize();
    view_buttons_->move(viewport_->width() - view_buttons_->width() - 24, 136); // under the cube
    no_view_->setGeometry(viewport_->rect());
    if (suggestions_->isHidden()) return;
    suggestions_->adjustSize();
    // Beside the place that was clicked, never over it, and always inside the view.
    const QSize room = viewport_->size(), size = suggestions_->size();
    int x = click_.x() + 22, y = click_.y() + 22;
    if (x + size.width() > room.width() - 8) x = click_.x() - 22 - size.width();
    if (y + size.height() > room.height() - 8) y = click_.y() - 22 - size.height();
    suggestions_->move(std::max(8, x), std::max(8, y));
}

void Window::delete_selected() {
    const QTreeWidgetItem *item = tree_->currentItem();
    if (!item || !tree_->hasFocus() || panel_->is_open()) return;
    const std::string kind = item->data(0, kKind).toString().toStdString(), name = item->data(0, kName).toString().toStdString();
    if (kind == "feature") run({{"cmd", "delete"}, {"feature", name}});
    else if (kind == "parameter" || kind == "check") run({{"cmd", "delete_" + kind}, {"name", name}});
}

void Window::tree_menu(QPoint position) {
    QTreeWidgetItem *item = tree_->itemAt(position);
    if (!item || item->data(0, kName).toString().isEmpty()) return;
    tree_->setCurrentItem(item);
    tree_->setFocus();
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction("Change", this, [this, name = item->data(0, kName).toString().toStdString()] { edit(name); });
    menu->addAction("Delete\tDel", this, [this] { delete_selected(); });
    menu->popup(tree_->viewport()->mapToGlobal(position));
}

// ---- Files

void Window::remember(const std::filesystem::path &path) {
    const QString file = QDir::toNativeSeparators(QFileInfo(text(to_utf8(path))).absoluteFilePath());
    QStringList recent = settings_.value("recent").toStringList();
    recent.removeAll(file);
    recent.prepend(file);
    settings_.setValue("recent", recent.mid(0, 10));
}

void Window::unless_unsaved(std::function<void()> then) {
    cancel();
    if (!model_->unsaved) return then();
    if (ask_to_discard) {
        if (ask_to_discard()) then();
        return;
    }
    auto *box = new QMessageBox(QMessageBox::NoIcon, "Vulcano", "Save the changes to this part?", QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton *yes = box->addButton("Save", QMessageBox::AcceptRole), *no = box->addButton("Don't save", QMessageBox::DestructiveRole);
    box->addButton("Cancel", QMessageBox::RejectRole);
    box->setDefaultButton(yes);
    connect(box, &QMessageBox::buttonClicked, this, [this, box, yes, no, then = std::move(then)](QAbstractButton *b) {
        if (b == no) then();
        else if (b == yes) ask_save(false, then);
    });
    box->open(); // does not stop the program, unlike exec
}

void Window::ask_open() {
    unless_unsaved([this] {
        const QString file = QFileDialog::getOpenFileName(this, "Open", settings_.value("folder").toString(), kOpenFilter);
        if (file.isEmpty()) return;
        settings_.setValue("folder", QFileInfo(file).absolutePath());
        open(path_of(file));
    });
}

void Window::ask_save(bool new_name, std::function<void()> then) {
    if (!new_name && !model_->file.empty()) return save(model_->file, std::move(then));
    const QString file = QFileDialog::getSaveFileName(this, "Save", settings_.value("folder").toString() + "/part.vpart", "Vulcano part (*.vpart)");
    if (file.isEmpty()) return;
    settings_.setValue("folder", QFileInfo(file).absolutePath());
    save(path_of(file), std::move(then));
}

void Window::ask_export() {
    const QString name = model_->file.empty() ? "part" : text(to_utf8(model_->file.stem()));
    const QString file = QFileDialog::getSaveFileName(this, "Export", settings_.value("folder").toString() + "/" + name + ".step", "STEP, for other CAD programs (*.step);;STL, for 3D printing (*.stl)");
    if (!file.isEmpty()) export_to(path_of(file));
}

void Window::ask_import() {
    const QString file = QFileDialog::getOpenFileName(this, "Import", settings_.value("folder").toString(), "STEP or STL (*.step *.stp *.stl)");
    if (!file.isEmpty()) run({{"cmd", "import"}, {"file", file.toStdString()}});
}

// ---- Events

void Window::closeEvent(QCloseEvent *e) {
    if (closing_ || !model_->unsaved) return e->accept();
    e->ignore();
    unless_unsaved([this] { closing_ = true, close(); });
}

void Window::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls() && e->mimeData()->urls().size() == 1 && e->mimeData()->urls()[0].isLocalFile()) e->acceptProposedAction();
}
void Window::dropEvent(QDropEvent *e) {
    const QString file = e->mimeData()->urls()[0].toLocalFile();
    unless_unsaved([this, file] { open(path_of(file)); });
}

void Window::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    place_floating();
}

bool Window::eventFilter(QObject *object, QEvent *e) {
    if (object == viewport_) {
        if (e->type() == QEvent::MouseButtonRelease) click_ = static_cast<QMouseEvent *>(e)->position().toPoint();
        else if (e->type() == QEvent::Resize) QMetaObject::invokeMethod(this, [this] { place_floating(); }, Qt::QueuedConnection);
        else if (e->type() == QEvent::KeyPress && panel_->is_open()) {
            const int key = static_cast<QKeyEvent *>(e)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) return confirm(), true;
        }
    }
    return QWidget::eventFilter(object, e);
}

} // namespace cad::gui
