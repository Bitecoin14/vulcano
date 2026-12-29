// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The panel on the right, which asks for the values of a command. It is made from the command table, so every command has one, with the
// same names and explanations that scripts and AI programs see.
#pragma once
#include "document.hpp"
#include "view.hpp"

#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace cad::gui {

QString in_words(const std::string &name); // "top_diameter" becomes "Top diameter"

class Panel : public QWidget {
public:
    explicit Panel(QWidget *parent = nullptr);

    // Asks for the values of a command. "values" are filled in already.
    void open(const Definition &definition, const Json &values, const Document &document);
    // Edits an existing feature, parameter or design check with these values.
    void edit(const Definition &definition, const std::string &name, const Json &values, const Document &document);
    void close_form();
    bool is_open() const { return definition_ != nullptr; }
    void set_picked(const std::vector<render::Picked> &picked); // what is selected in the view now
    bool wants_edges() const { return edges_ >= 0; }
    bool wants_place() const { return place_ >= 0; }
    // A face was clicked: puts the feature there. With "another", next to those that are there already, if the command allows it.
    void set_place(const Vec3 &point, const Vec3 &normal, bool another);
    // Empty: all is well. If the text names a size that works, there is a button for it.
    void show_problem(const QString &text);
    QString problem() const;
    void set_value(const std::string &name, const QString &text); // as if it had been typed

    // The command as it is entered now, or null if something is still missing.
    Json command() const;
    const std::string &name() const { return name_; } // of what is edited, or empty

    std::function<void()> on_change, on_ok, on_cancel;

private:
    struct Field {
        Param param;
        std::vector<QWidget *> inputs; // for places three each
        Json value;                    // of fields without an input, such as selected edges
        QLabel *note = nullptr;        // says what is selected
        QVBoxLayout *rows = nullptr;   // places
    };
    void build(const Definition &definition, const Json &values, const Document &document);
    void add(QVBoxLayout *layout, const Param &param, const Json &value, const Document &document);
    void remove_form();
    void add_place(std::size_t field, const Json &point);
    QLineEdit *line(const Param &param, const QString &text, const QString &empty);
    Json read(const Field &field) const; // null if it is empty
    void changed();

    const Definition *definition_ = nullptr;
    std::string name_;
    bool feature_ = false; // "name_" is a feature, which is changed with "edit"
    Json before_;          // the values it had
    std::vector<Field> fields_;
    int edges_ = -1, place_ = -1; // the fields that clicks in the view fill in
    QWidget *form_ = nullptr;
    QVBoxLayout *outer_;
    QLabel *title_, *problem_;
    QPushButton *ok_, *cancel_, *repair_;
    QString repair_value_;
    bool filling_ = false;
};

} // namespace cad::gui
