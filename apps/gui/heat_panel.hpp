// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The heatmaps at the bottom of the window (features PF-05 to PF-07 and PF-09): which feature is slow or large, what the program is doing
// now, how quickly it answers, and which faces have many triangles. It is only made when somebody opens it.
#pragma once
#include "document.hpp"
#include "look.hpp"
#include "view.hpp"

#include <QWidget>

#include <functional>
#include <vector>

class QButtonGroup;
class QLabel;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeWidget;

namespace cad::gui {

// Coloured cells in rows, with a name before and a text after each row.
class HeatGrid : public QWidget {
public:
    struct Cell {
        double share = 0; // 0 to 1: how dark
        QString text;     // written into the cell, if it is not empty
        QString help;     // under the mouse
    };
    struct Row {
        QString name;
        std::vector<Cell> cells;
        QString end;
    };
    explicit HeatGrid(QWidget *parent = nullptr);
    // "columns" are written above the borders between the cells. "limit" is the border to mark, or -1.
    void set(std::vector<Row> rows, std::vector<QString> columns, int limit = -1);
    void set_look(const Look &look);
    const std::vector<Row> &rows() const { return rows_; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    QRectF cell(std::size_t row, std::size_t column) const;
    int before() const, after() const; // the width of the names and of the texts at the end
    std::vector<Row> rows_;
    std::vector<QString> columns_;
    int limit_ = -1;
    Look look_;
};

class HeatPanel : public QWidget {
public:
    enum class Tab { Features, Now, Reaction, Model };
    explicit HeatPanel(const Look &look, QWidget *parent = nullptr);
    void set_look(const Look &look);
    void show_tab(Tab tab);
    Tab tab() const;
    // What the features cost, and the bodies as they are shown.
    void set_model(const std::vector<FeatureCost> &costs, const std::vector<std::shared_ptr<const render::Ready>> &bodies);
    void refresh(); // reads the recorder again. "Now" does this every second

    std::function<void()> on_measure, on_save, on_close;
    std::function<void()> before_reading;                       // finishes what is being recorded
    std::function<void(Tab)> on_tab;
    std::function<void(const std::string &feature)> on_open;    // double click
    std::function<void(const std::string &name, bool face)> on_point; // the mouse is over this feature or face. Empty: over none

    // For tests.
    QTreeWidget &features() { return *features_; }
    QTreeWidget &faces() { return *faces_; }
    HeatGrid &now() { return *now_; }
    HeatGrid &reaction() { return *reaction_; }
    QString note() const;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QTreeWidget *table(const QStringList &titles, bool faces);
    void say();
    Look look_;
    QButtonGroup *tabs_ = nullptr;
    QStackedWidget *pages_ = nullptr;
    QLabel *note_ = nullptr;
    QToolButton *measure_ = nullptr, *save_ = nullptr, *close_ = nullptr;
    QTreeWidget *features_ = nullptr, *faces_ = nullptr;
    HeatGrid *now_ = nullptr, *reaction_ = nullptr;
    QTimer *second_ = nullptr;
    QString about_features_, about_faces_;
};

} // namespace cad::gui
