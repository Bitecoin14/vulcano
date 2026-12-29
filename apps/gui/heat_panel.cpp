// SPDX-License-Identifier: LGPL-2.1-or-later
//
// First HeatGrid, which paints the cells. Then the tables, which are normal tables with a bar in each cell. Then the panel with its four
// pages. All colours come from one scale, and every colour has its number beside it or under the mouse.
#include "heat_panel.hpp"

#include "perf_report.hpp"
#include "reactions.hpp"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace cad::gui {
namespace {

constexpr int kSeconds = 60; // that "Now" shows
constexpr int kValue = Qt::UserRole, kShare = Qt::UserRole + 1;

QString text(const std::string &s) { return QString::fromStdString(s); }
QString text(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
QString in_ms(double ms) {
    if (ms <= 0) return "-";
    return ms >= 1000 ? QString::number(ms / 1000, 'f', 2) + " s" : ms >= 10 ? QString::number(ms, 'f', 0) + " ms" : ms >= 0.1 ? QString::number(ms, 'f', 1) + " ms" : "under 0.1 ms";
}
QString in_bytes(double b) { return b <= 0 ? "-" : b >= 1048576 ? QString::number(b / 1048576, 'f', 1) + " MB" : QString::number(std::max(1.0, b / 1024), 'f', 0) + " KB"; }
QString in_numbers(double n) { return n <= 0 ? "-" : QLocale(QLocale::English).toString(static_cast<qlonglong>(n)); }

QColor heat(const Look &look, double share) {
    const int level = perf::heat_level(share);
    return level == 0 ? look.hover : look.heat[static_cast<std::size_t>(level) - 1];
}

// Sorts by the value and not by its text.
class Row : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem &other) const override {
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(c, kValue), b = other.data(c, kValue);
        return a.isValid() && b.isValid() ? a.toDouble() < b.toDouble() : QTreeWidgetItem::operator<(other);
    }
};

// A bar with the number to its right.
class Bar : public QStyledItemDelegate {
public:
    Bar(const Look &look, QObject *parent) : QStyledItemDelegate(parent), look_(look) {}
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const QVariant share = index.data(kShare);
        if (!share.isValid()) return QStyledItemDelegate::paint(p, option, index);
        p->save();
        if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver)) p->fillRect(option.rect, look_.hover);
        const QRect room = option.rect.adjusted(6, 0, -8, 0);
        const int number = option.fontMetrics.horizontalAdvance("under 0.1 ms") + 10;
        const double most = std::max(10, room.width() - number);
        if (share.toDouble() > 0) {
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen), p->setBrush(heat(look_, share.toDouble()));
            p->drawRoundedRect(QRectF(room.left(), room.center().y() - 4, std::max(3.0, most * share.toDouble()), 10), 2, 2);
        }
        p->setPen(look_.ink);
        p->drawText(room, Qt::AlignRight | Qt::AlignVCenter, index.data().toString());
        p->restore();
    }

private:
    const Look &look_; // of the panel, which owns this
};

void set_value(QTreeWidgetItem *item, int column, double value, double most, const QString &words) {
    item->setText(column, words);
    item->setData(column, kValue, value), item->setData(column, kShare, most > 0 ? value / most : 0.0);
}

} // namespace

// ---- The grid

HeatGrid::HeatGrid(QWidget *parent) : QWidget(parent) { setMinimumWidth(560); }

void HeatGrid::set(std::vector<Row> rows, std::vector<QString> columns, int limit) {
    rows_ = std::move(rows), columns_ = std::move(columns), limit_ = limit;
    QStringList words; // for screen readers
    for (const Row &r : rows_) words.push_back(r.name + ": " + r.end);
    setAccessibleDescription(words.join(". "));
    setMinimumHeight(sizeHint().height());
    updateGeometry(), update();
}
void HeatGrid::set_look(const Look &look) { look_ = look, update(); }

int HeatGrid::before() const {
    int w = 0;
    for (const Row &r : rows_) w = std::max(w, fontMetrics().horizontalAdvance(r.name));
    return w + 24;
}
int HeatGrid::after() const {
    int w = 0;
    for (const Row &r : rows_) w = std::max(w, fontMetrics().horizontalAdvance(r.end));
    return w + 24;
}
QSize HeatGrid::sizeHint() const { return {640, 26 + static_cast<int>(rows_.size()) * 24 + 6}; }

QRectF HeatGrid::cell(std::size_t row, std::size_t column) const {
    const double left = before(), each = (width() - left - after()) / static_cast<double>(std::max<std::size_t>(1, rows_[row].cells.size()));
    return {left + each * static_cast<double>(column) + 1, 26 + 24 * static_cast<double>(row) + 1, each - 2, 22};
}

void HeatGrid::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (rows_.empty()) return;
    p.setRenderHint(QPainter::Antialiasing);
    for (std::size_t r = 0; r < rows_.size(); ++r) {
        const Row &row = rows_[r];
        const QRectF first = cell(r, 0), last = cell(r, row.cells.size() - 1);
        p.setPen(look_.ink);
        p.drawText(QRectF(0, first.top(), before() - 12, 22), Qt::AlignRight | Qt::AlignVCenter, row.name);
        p.drawText(QRectF(last.right() + 1, first.top(), after() - 12, 22), Qt::AlignRight | Qt::AlignVCenter, row.end);
        for (std::size_t c = 0; c < row.cells.size(); ++c) {
            const QColor colour = heat(look_, row.cells[c].share);
            p.setPen(Qt::NoPen), p.setBrush(colour);
            p.drawRoundedRect(cell(r, c), 2, 2);
            if (row.cells[c].text.isEmpty()) continue;
            p.setPen(on(colour));
            p.drawText(cell(r, c), Qt::AlignCenter, row.cells[c].text);
        }
    }
    // The names of the columns, each above the border where it ends.
    p.setPen(look_.faint);
    for (std::size_t c = 0; c < columns_.size(); ++c) {
        if (columns_[c].isEmpty()) continue;
        const double x = cell(0, 0).left() - 1 + (cell(0, 0).width() + 2) * static_cast<double>(c);
        p.drawText(QRectF(x - 60, 2, 120, 22), Qt::AlignCenter, columns_[c]);
    }
    if (limit_ >= 0) {
        const double x = cell(0, 0).left() - 1 + (cell(0, 0).width() + 2) * limit_;
        p.setPen(QPen(look_.error, 2));
        p.drawLine(QPointF(x, 24), QPointF(x, 26 + 24 * static_cast<double>(rows_.size())));
    }
}

bool HeatGrid::event(QEvent *e) {
    if (e->type() != QEvent::ToolTip) return QWidget::event(e);
    const auto *help = static_cast<QHelpEvent *>(e);
    for (std::size_t r = 0; r < rows_.size(); ++r)
        for (std::size_t c = 0; c < rows_[r].cells.size(); ++c)
            if (cell(r, c).contains(help->pos())) return QToolTip::showText(help->globalPos(), rows_[r].cells[c].help, this), true;
    return QToolTip::hideText(), true;
}

// ---- The panel

HeatPanel::HeatPanel(const Look &look, QWidget *parent) : QWidget(parent), look_(look) {
    setObjectName("heat");
    setAttribute(Qt::WA_StyledBackground);
    setAccessibleName("Heatmaps");
    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(8, 4, 8, 6);
    all->setSpacing(4);
    auto *top = new QHBoxLayout;
    top->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    const std::pair<const char *, const char *> tabs[] = {{"Features", "Which step of this part is slow or large"}, {"Now", "What the program did in the last minute"},
                                                          {"Reaction", "How quickly the window answered you"}, {"Model", "Which faces have many triangles"}};
    for (int i = 0; i < 4; ++i) {
        auto *b = new QToolButton;
        b->setText(tabs[i].first), b->setToolTip(tabs[i].second);
        b->setCheckable(true);
        tabs_->addButton(b, i);
        top->addWidget(b);
    }
    top->addSpacing(12);
    top->addWidget(note_ = new QLabel, 1);
    note_->setObjectName("faint");
    note_->setMinimumWidth(60);
    const auto button = [&](const char *words, const char *help, std::function<void()> HeatPanel::*action) {
        auto *b = new QToolButton;
        b->setText(words), b->setToolTip(help), b->setAccessibleName(*words ? words : help);
        connect(b, &QToolButton::clicked, this, [this, action] { if (this->*action) (this->*action)(); });
        top->addWidget(b);
        return b;
    };
    measure_ = button("Measure now", "Calculates every feature once more in the background, to find out how long each takes. The part does not change.", &HeatPanel::on_measure);
    save_ = button("Save as page", "Writes everything that was recorded into one file that any browser can show", &HeatPanel::on_save);
    close_ = button("", "Close the heatmaps", &HeatPanel::on_close);
    close_->setIcon(icon("close"));
    all->addLayout(top);

    pages_ = new QStackedWidget;
    const auto scrolling = [&](QWidget *inside) {
        auto *area = new QScrollArea;
        area->setWidgetResizable(true);
        area->setWidget(inside);
        inside->setAutoFillBackground(false);
        area->viewport()->setAutoFillBackground(false);
        return area;
    };
    pages_->addWidget(features_ = table({"Step", "Feature", "Time", "Memory", "Triangles"}, false));
    pages_->addWidget(scrolling(now_ = new HeatGrid));
    pages_->addWidget(scrolling(reaction_ = new HeatGrid));
    pages_->addWidget(faces_ = table({"Face", "Triangles"}, true));
    now_->setAccessibleName("Activity in the last minute"), reaction_->setAccessibleName("Reaction times");
    all->addWidget(pages_, 1);

    second_ = new QTimer(this);
    second_->setInterval(1000);
    connect(second_, &QTimer::timeout, this, [this] { refresh(); });
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int i) { show_tab(static_cast<Tab>(i)); });
    set_look(look);
    show_tab(Tab::Features);
}

QTreeWidget *HeatPanel::table(const QStringList &titles, bool faces) {
    auto *t = new QTreeWidget;
    t->setHeaderLabels(titles);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setMouseTracking(true);
    t->setSortingEnabled(true);
    t->setItemDelegate(new Bar(look_, t));
    t->header()->setStretchLastSection(true);
    t->setAccessibleName(titles[0] + " table");
    const int name = faces ? 0 : 1;
    const auto point = [this, name, faces](const QTreeWidgetItem *item) {
        if (on_point) on_point(item ? item->text(name).toStdString() : std::string(), faces);
    };
    connect(t, &QTreeWidget::itemEntered, this, [point](QTreeWidgetItem *item, int) { point(item); });
    connect(t, &QTreeWidget::currentItemChanged, this, [t, point](QTreeWidgetItem *item, QTreeWidgetItem *) { if (t->hasFocus()) point(item); });
    if (!faces) connect(t, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) { if (on_open) on_open(item->text(1).toStdString()); });
    return t;
}

void HeatPanel::set_look(const Look &look) {
    look_ = look;
    now_->set_look(look_), reaction_->set_look(look_);
    features_->viewport()->update(), faces_->viewport()->update();
}

HeatPanel::Tab HeatPanel::tab() const { return static_cast<Tab>(pages_->currentIndex()); }
QString HeatPanel::note() const { return note_->text(); }

void HeatPanel::show_tab(Tab tab) {
    tabs_->button(static_cast<int>(tab))->setChecked(true);
    pages_->setCurrentIndex(static_cast<int>(tab));
    measure_->setVisible(tab == Tab::Features);
    if (on_point) on_point({}, false);
    refresh();
    if (tab == Tab::Now && isVisible()) second_->start();
    else second_->stop();
    if (on_tab) on_tab(tab);
}

void HeatPanel::say() {
    const QString words[] = {about_features_, "The last 60 seconds. Each column is one second. Time inside other work counts once.",
                             "From the mouse or key to the finished picture. Beyond the red line, people notice the wait.", about_faces_};
    note_->setText(words[pages_->currentIndex()]);
    note_->setToolTip(note_->text());
}

void HeatPanel::set_model(const std::vector<FeatureCost> &costs, const std::vector<std::shared_ptr<const render::Ready>> &bodies) {
    std::map<std::string, std::size_t> triangles; // of each feature
    std::vector<std::pair<std::string, std::size_t>> faces;
    for (const auto &body : bodies)
        for (const auto &[face, n] : body->triangles_of_faces()) {
            triangles[face.empty() ? body->name() : feature_of(face)] += n;
            faces.emplace_back(face.empty() ? body->name() : face, n);
        }
    double ms = 0, slowest = 0, bytes = 0, largest = 0, all = 0, most = 0;
    bool unknown = false;
    for (const FeatureCost &c : costs) {
        const auto n = static_cast<double>(triangles[c.name]), b = static_cast<double>(c.bytes);
        ms += c.ms, slowest = std::max(slowest, c.ms), bytes += b, largest = std::max(largest, b), all += n, most = std::max(most, n);
        unknown = unknown || c.ms <= 0;
    }
    // Sorting is switched off while filling, otherwise every new row would be sorted in.
    features_->setSortingEnabled(false);
    features_->clear();
    for (std::size_t i = 0; i < costs.size(); ++i) {
        const FeatureCost &c = costs[i];
        auto *item = new Row(features_);
        item->setText(0, QString::number(i + 1)), item->setData(0, kValue, static_cast<double>(i));
        item->setText(1, text(c.name));
        set_value(item, 2, c.ms, slowest, in_ms(c.ms));
        set_value(item, 3, static_cast<double>(c.bytes), largest, in_bytes(static_cast<double>(c.bytes)));
        set_value(item, 4, static_cast<double>(triangles[c.name]), most, in_numbers(static_cast<double>(triangles[c.name])));
        for (int k = 0; k < 5; ++k) item->setToolTip(k, "Double-click to change it");
    }
    features_->setSortingEnabled(true);
    if (features_->header()->sortIndicatorSection() > 4 || !features_->property("arranged").toBool()) {
        features_->sortByColumn(0, Qt::AscendingOrder);
        features_->setColumnWidth(0, 56), features_->setColumnWidth(1, 180);
        for (int k = 2; k < 4; ++k) features_->setColumnWidth(k, 240);
        features_->setProperty("arranged", true);
        faces_->sortByColumn(1, Qt::DescendingOrder);
        faces_->setColumnWidth(0, 320);
    }
    about_features_ = costs.empty() ? "The part is empty."
                      : ms <= 0     ? "This part was opened, not calculated, so there are no times yet."
                                    : "Together " + in_ms(ms) + (unknown ? " for those that were calculated since the part was opened" : "") + ", about " + in_bytes(bytes) + ", " + in_numbers(all) + " triangles.";

    constexpr std::size_t kFaces = 200; // more rows help nobody
    std::stable_sort(faces.begin(), faces.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    faces_->setSortingEnabled(false);
    faces_->clear();
    for (std::size_t i = 0; i < std::min(kFaces, faces.size()); ++i) {
        auto *item = new Row(faces_);
        item->setText(0, text(faces[i].first));
        set_value(item, 1, static_cast<double>(faces[i].second), static_cast<double>(faces[0].second), in_numbers(static_cast<double>(faces[i].second)));
    }
    faces_->setSortingEnabled(true);
    about_faces_ = faces.empty() ? "The part is empty."
                                 : in_numbers(all) + " triangles on " + in_numbers(static_cast<double>(faces.size())) + " faces" + (faces.size() > kFaces ? ", the 200 heaviest are listed" : "") +
                                       ". The heaviest face has " + in_numbers(static_cast<double>(faces[0].second)) + ".";
    say();
}

void HeatPanel::refresh() {
    say();
    if (tab() == Tab::Now) {
        if (before_reading) before_reading();
        const std::uint64_t slice = 1'000'000'000, end = perf::now_ns(), length = slice * kSeconds;
        const auto busy = perf::activity(perf::Recorder::instance().snapshot(), end > length ? end - length : 0, slice, kSeconds);
        std::vector<HeatGrid::Row> rows;
        for (std::size_t s = 0; s < busy.size(); ++s) {
            HeatGrid::Row row{text(perf::kSubsystemNames[s]), {}, {}};
            double sum = 0;
            for (std::size_t i = 0; i < busy[s].size(); ++i) {
                sum += busy[s][i];
                row.cells.push_back({busy[s][i] < 0.05 ? 0 : busy[s][i] / 1000, {}, row.name + ", " + QString::number(kSeconds - static_cast<int>(i)) + " s ago: " + in_ms(busy[s][i])});
            }
            row.end = in_ms(sum);
            if (sum > 0) rows.push_back(std::move(row));
        }
        std::vector<QString> columns(kSeconds + 1);
        for (const int ago : {60, 45, 30, 15}) columns[static_cast<std::size_t>(kSeconds - ago)] = QString::number(ago) + " s ago";
        columns[kSeconds] = "now";
        now_->set(std::move(rows), std::move(columns));
    }
    if (tab() == Tab::Reaction) {
        const perf::Reactions &table = perf::Reactions::instance();
        std::vector<HeatGrid::Row> rows;
        for (std::size_t a = 0; a < perf::kActionNames.size(); ++a) {
            const auto action = static_cast<perf::Action>(a);
            const std::uint32_t total = table.total(action);
            if (total == 0) continue;
            HeatGrid::Row row{text(perf::kActionNames[a]), {}, QLocale(QLocale::English).toString(total) + (total == 1 ? " time" : " times")};
            for (std::size_t c = 0; c < perf::kReactionColumns; ++c) {
                const std::uint32_t n = table.at(action, c);
                const QString range = c < perf::kReactionLimits.size() ? "under " + QString::number(perf::kReactionLimits[c]) + " ms" : QString::number(perf::kReactionLimits.back()) + " ms or more";
                row.cells.push_back({static_cast<double>(n) / total, n ? QString::number(n) : QString(), row.name + ", " + range + ": " + QString::number(n) + " of " + QString::number(total)});
            }
            rows.push_back(std::move(row));
        }
        std::vector<QString> columns{QString()};
        int limit = -1;
        for (std::size_t c = 0; c < perf::kReactionLimits.size(); ++c) {
            columns.push_back(QString::number(perf::kReactionLimits[c]) + " ms");
            if (perf::kReactionLimits[c] == 100) limit = static_cast<int>(c) + 1;
        }
        reaction_->set(std::move(rows), std::move(columns), limit);
    }
}

void HeatPanel::showEvent(QShowEvent *e) {
    QWidget::showEvent(e);
    if (tab() == Tab::Now) second_->start();
    refresh();
}
void HeatPanel::hideEvent(QHideEvent *e) {
    QWidget::hideEvent(e);
    second_->stop(); // nothing happens while nobody looks
}
void HeatPanel::leaveEvent(QEvent *e) {
    QWidget::leaveEvent(e);
    if (on_point) on_point({}, false);
}

} // namespace cad::gui
