// SPDX-License-Identifier: LGPL-2.1-or-later
//
// build makes one field for each value of a command, depending on its type. read turns a field back into JSON, and command puts the
// whole command together. If a feature is edited, only the values that changed are sent.
#include "panel.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cad::gui {
namespace {

QString text_of(const Json &v) { return v.is_null() ? QString() : v.is_string() ? QString::fromStdString(v.get<std::string>()) : v.is_number() ? QString::fromStdString(format(v.get<double>())) : QString::fromStdString(v.dump()); }

// Numbers stay numbers, everything else is an expression.
Json value_of(const QString &typed) {
    QString text = typed.trimmed();
    if (text.isEmpty()) return nullptr;
    bool number = false;
    const double v = QString(text).replace(',', '.').toDouble(&number); // "2,5" is a number in much of the world
    return number ? Json(v) : Json(text.toStdString());
}

// What happens if the value is left out, from the explanation: "Depth. Leave out to drill through the whole body."
QString when_empty(const Param &p) {
    if (p.required) return {};
    static const QRegularExpression said("(?:Default: |Leave out to )([^.]+)");
    const auto found = said.match(QString::fromStdString(p.help));
    return found.hasMatch() ? found.captured(1).remove('"') : QString("not used");
}

constexpr const char *kPickEdges = "Click edges or faces in the 3D view.";

} // namespace

QString in_words(const std::string &name) {
    if (name == "at") return "Place";
    QString out = QString::fromStdString(name).replace('_', ' ');
    if (!out.isEmpty()) out[0] = out[0].toUpper();
    return out;
}

Panel::Panel(QWidget *parent) : QWidget(parent) {
    setObjectName("panel");
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(236);
    outer_ = new QVBoxLayout(this);
    outer_->setContentsMargins(14, 13, 14, 13);
    outer_->setSpacing(10);
    title_ = new QLabel;
    title_->setObjectName("title");
    problem_ = new QLabel;
    problem_->setObjectName("error");
    problem_->setWordWrap(true);
    ok_ = new QPushButton("OK");
    ok_->setObjectName("ok");
    cancel_ = new QPushButton("Cancel");
    outer_->addWidget(title_);
    repair_ = new QPushButton;
    outer_->addWidget(problem_);
    outer_->addWidget(repair_);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(ok_, 1);
    buttons->addWidget(cancel_, 1);
    outer_->addLayout(buttons);
    connect(ok_, &QPushButton::clicked, this, [this] { if (on_ok) on_ok(); });
    connect(repair_, &QPushButton::clicked, this, [this] {
        for (const char *name : {"radius", "distance"}) set_value(name, repair_value_);
    });
    connect(cancel_, &QPushButton::clicked, this, [this] { if (on_cancel) on_cancel(); });
    hide();
}

void Panel::open(const Definition &definition, const Json &values, const Document &document) {
    name_.clear(), feature_ = false;
    title_->setText(in_words(definition.name));
    build(definition, values, document);
}

void Panel::edit(const Definition &definition, const std::string &name, const Json &values, const Document &document) {
    name_ = name, feature_ = definition.is_feature;
    title_->setText(QString::fromStdString(name));
    build(definition, values, document);
}

// Goes through the values of the command. Required ones and a few common ones are shown at once, the others under "More options".
// What can't be typed by hand is left out.
void Panel::build(const Definition &definition, const Json &values, const Document &document) {
    remove_form();
    filling_ = true;
    definition_ = &definition, before_ = values;
    title_->setToolTip(QString::fromStdString(definition.help));

    auto *area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *inside = new QWidget;
    auto *layout = new QVBoxLayout(inside);
    layout->setContentsMargins(0, 0, 4, 0);
    layout->setSpacing(4);
    area->setWidget(inside);
    form_ = area;
    outer_->insertWidget(1, area, 1);

    auto *more = new QWidget;
    auto *more_layout = new QVBoxLayout(more);
    more_layout->setContentsMargins(0, 0, 0, 0);
    more_layout->setSpacing(4);
    bool filled = false;
    static const std::vector<std::string> common{"at", "centre", "corner", "depth", "distance", "operation", "equals"};
    for (const Param &p : definition.params) {
        if (!name_.empty() && p.name == "name") continue; // names stay, because other features refer to them
        if (p.name == "body" && document.bodies().size() < 2) continue;
        if (p.type == ParamType::Content || p.type == ParamType::Shapes || p.type == ParamType::Constraints) continue; // not typed by hand
        const Json value = values.contains(p.name) ? values[p.name] : Json();
        const bool first = p.required || std::find(common.begin(), common.end(), p.name) != common.end();
        add(first ? layout : more_layout, p, value, document);
        filled = filled || (!first && !value.is_null());
    }
    if (more_layout->count() > 0) {
        auto *fold = new QToolButton;
        fold->setText("More options");
        fold->setCheckable(true);
        fold->setArrowType(Qt::RightArrow);
        fold->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(fold, &QToolButton::toggled, this, [fold, more](bool on) { more->setVisible(on), fold->setArrowType(on ? Qt::DownArrow : Qt::RightArrow); });
        layout->addSpacing(5);
        layout->addWidget(fold);
        layout->addWidget(more);
        more->hide();
        fold->setChecked(filled);
    } else delete more;
    auto *hint = new QLabel("You can also type sums, such as <b>20 mm / 2</b>, and the names of parameters.");
    hint->setObjectName("faint");
    hint->setWordWrap(true);
    layout->addSpacing(8);
    layout->addWidget(hint);
    layout->addStretch(1);
    filling_ = false;
    show_problem({});
    show();
    for (const Field &f : fields_)
        if (auto *edit = f.inputs.empty() ? nullptr : qobject_cast<QLineEdit *>(f.inputs[0])) {
            edit->setFocus(), edit->selectAll();
            break;
        }
    changed();
}

void Panel::remove_form() {
    definition_ = nullptr, edges_ = -1, place_ = -1;
    fields_.clear();
    if (!form_) return;
    outer_->removeWidget(form_);
    form_->hide();
    form_->deleteLater(); // the click that closes it may still be running
    form_ = nullptr;
}

void Panel::close_form() {
    remove_form();
    name_.clear(), feature_ = false;
    hide();
}

QLineEdit *Panel::line(const Param &p, const QString &text, const QString &empty) {
    auto *edit = new QLineEdit(text);
    edit->setToolTip(QString::fromStdString(p.help));
    edit->setPlaceholderText(empty);
    edit->setAccessibleName(in_words(p.name) + (p.type == ParamType::Point || p.type == ParamType::Points ? " " + empty : ""));
    connect(edit, &QLineEdit::textEdited, this, [this] { changed(); });
    connect(edit, &QLineEdit::returnPressed, this, [this] { if (on_ok && ok_->isEnabled()) on_ok(); });
    return edit;
}

void Panel::add_place(std::size_t index, const Json &point) {
    Field &f = fields_[index];
    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    for (std::size_t i = 0; i < 3; ++i) {
        auto *edit = line(f.param, point.is_array() && i < point.size() ? text_of(point[i]) : QString(), QString("xyz"[i]));
        row->addWidget(edit);
        f.inputs.push_back(edit);
    }
    f.rows->addLayout(row);
}

// The controls for one value. Its type decides which ones.
void Panel::add(QVBoxLayout *layout, const Param &p, const Json &value, const Document &document) {
    const std::size_t index = fields_.size();
    fields_.push_back({p, {}, value});
    Field &field = fields_.back();
    const QString help = QString::fromStdString(p.help);
    const auto name = [&] {
        auto *label = new QLabel(in_words(p.name));
        label->setObjectName("faint");
        label->setToolTip(help);
        layout->addSpacing(5);
        layout->addWidget(label);
    };
    const auto choice = [&](const std::vector<std::string> &choices, const QString &empty) {
        auto *box = new QComboBox;
        box->setToolTip(help);
        box->setAccessibleName(in_words(p.name));
        if (!p.required) box->addItem(empty, QString());
        for (const std::string &c : choices) box->addItem(QString::fromStdString(c), QString::fromStdString(c));
        const QString wanted = value.is_array() && value.size() == 1 && value[0].is_string() ? text_of(value[0]) : text_of(value);
        if (!wanted.isEmpty() && box->findData(wanted) < 0) box->addItem(wanted, wanted); // such as a slanted direction
        box->setCurrentIndex(std::max(0, box->findData(wanted)));
        connect(box, &QComboBox::activated, this, [this] { changed(); });
        field.inputs.push_back(box);
        layout->addWidget(box);
    };
    switch (p.type) {
    case ParamType::Flag: {
        auto *box = new QCheckBox(in_words(p.name));
        box->setToolTip(help);
        box->setChecked(value.is_boolean() && value.get<bool>());
        connect(box, &QCheckBox::toggled, this, [this] { changed(); });
        layout->addWidget(box);
        field.inputs.push_back(box);
        break;
    }
    case ParamType::Choice: name(), choice(p.choices, p.name == "operation" ? "join" : when_empty(p)); break;
    case ParamType::Direction: name(), choice({"x", "-x", "y", "-y", "z", "-z"}, when_empty(p)); break;
    case ParamType::Point:
    case ParamType::Points: {
        name();
        field.rows = new QVBoxLayout;
        field.rows->setSpacing(4);
        layout->addLayout(field.rows);
        if (value.is_array() && !value.empty() && value[0].is_array())
            for (const Json &point : value) add_place(index, point);
        else add_place(index, value);
        if (p.name != "size" && place_ < 0) place_ = static_cast<int>(index);
        if (p.type == ParamType::Points) {
            auto *another = new QToolButton;
            another->setText("Add another place");
            connect(another, &QToolButton::clicked, this, [this, index] { add_place(index, nullptr); });
            layout->addWidget(another);
        }
        break;
    }
    case ParamType::Edges: {
        name();
        field.note = new QLabel;
        field.note->setWordWrap(true);
        layout->addWidget(field.note);
        const std::size_t count = value.is_array() ? value.size() : 0;
        field.note->setText(count ? QString("%1 chosen. Click others to replace them.").arg(count) : QString(kPickEdges));
        edges_ = static_cast<int>(index);
        break;
    }
    case ParamType::Name:
    case ParamType::Names: {
        std::vector<std::string> choices;
        if (p.name == "sketch") {
            for (const Feature &f : document.features)
                if (f.type == "sketch") choices.push_back(f.name);
        } else if (p.name == "body" || p.name == "tools") {
            for (const Body &b : document.bodies()) choices.push_back(b.name);
        }
        name();
        if (!choices.empty() && !(value.is_array() && value.size() > 1)) {
            choice(choices, "automatic");
            break;
        }
        QStringList names;
        if (value.is_array())
            for (const Json &v : value) names << text_of(v);
        auto *edit = line(p, value.is_array() ? names.join(", ") : text_of(value), p.required ? "" : "automatic");
        layout->addWidget(edit);
        field.inputs.push_back(edit);
        break;
    }
    default: {
        name();
        auto *edit = line(p, text_of(value), when_empty(p));
        layout->addWidget(edit);
        field.inputs.push_back(edit);
    }
    }
}

// The opposite of add. Null means that nothing is there, or not everything yet.
Json Panel::read(const Field &f) const {
    if (f.inputs.empty()) return f.value;
    if (const auto *box = qobject_cast<const QCheckBox *>(f.inputs[0])) return box->isChecked() ? Json(true) : f.value.is_null() ? Json() : Json(false);
    if (const auto *box = qobject_cast<const QComboBox *>(f.inputs[0])) {
        const std::string chosen = box->currentData().toString().toStdString();
        if (chosen.empty()) return nullptr;
        if (f.param.type == ParamType::Names) return Json::array({chosen});
        if (chosen[0] == '[') return Json::parse(chosen, nullptr, false);
        return chosen;
    }
    const auto typed = [&](std::size_t i) { return static_cast<const QLineEdit *>(f.inputs[i])->text().trimmed(); };
    if (f.rows) {
        Json places = Json::array();
        for (std::size_t i = 0; i + 2 < f.inputs.size(); i += 3) {
            const Json point{value_of(typed(i)), value_of(typed(i + 1)), value_of(typed(i + 2))};
            const auto empty = std::count_if(point.begin(), point.end(), [](const Json &v) { return v.is_null(); });
            if (empty == 3) continue;
            if (empty) return nullptr; // still being typed
            places.push_back(point);
        }
        if (places.empty()) return nullptr;
        return places.size() == 1 ? places[0] : places;
    }
    if (typed(0).isEmpty()) return nullptr;
    if (f.param.type == ParamType::Names) {
        Json names = Json::array();
        for (const QString &n : typed(0).split(',', Qt::SkipEmptyParts)) names.push_back(n.trimmed().toStdString());
        return names;
    }
    if (f.param.type == ParamType::Text || f.param.type == ParamType::Name) return typed(0).toStdString();
    return value_of(typed(0));
}

Json Panel::command() const {
    if (!definition_) return nullptr;
    Json values = Json::object();
    for (const Field &f : fields_) {
        const std::string &key = f.param.name;
        const Json value = read(f);
        if (value.is_null() || (value.is_array() && value.empty())) {
            if (f.param.required) return nullptr;
            if (feature_ && before_.contains(key)) values[key] = nullptr; // back to the default
        } else if (!feature_ || !before_.contains(key) || before_[key] != value) values[key] = value;
    }
    if (feature_) return {{"cmd", "edit"}, {"feature", name_}, {"set", values}};
    Json out{{"cmd", definition_->name}};
    if (!name_.empty()) out["name"] = name_;
    out.update(values);
    return out;
}

void Panel::set_picked(const std::vector<render::Picked> &picked) {
    if (edges_ < 0) return;
    Field &f = fields_[static_cast<std::size_t>(edges_)];
    if (picked.empty() && !name_.empty()) return; // the edges it has already stay until others are chosen
    f.value = Json::array();
    std::size_t faces = 0;
    for (const render::Picked &p : picked) {
        if (p.kind == render::Picked::Kind::Face) f.value.push_back({{"face", p.faces[0]}}), ++faces;
        else {
            Json edge{{"between", p.faces}};
            if (!p.alone) edge["near"] = {p.position.x, p.position.y, p.position.z};
            f.value.push_back(std::move(edge));
        }
    }
    const std::size_t edges = picked.size() - faces;
    QStringList said;
    if (edges) said << QString("%1 %2").arg(edges).arg(edges == 1 ? "edge" : "edges");
    if (faces) said << QString("all edges of %1 %2").arg(faces).arg(faces == 1 ? "face" : "faces");
    f.note->setText(said.isEmpty() ? QString(kPickEdges) : said.join(" and "));
    changed();
}

void Panel::set_place(const Vec3 &point, const Vec3 &normal, bool another) {
    if (place_ < 0) return;
    const double p[] = {point.x, point.y, point.z}, n[] = {normal.x, normal.y, normal.z};
    int across = -1; // the axis that the face is square to
    for (int i = 0; i < 3; ++i)
        if (std::abs(std::abs(n[i]) - 1) < 1e-9) across = i;
    const auto rounded = [](double v, double step) { return std::round(v / step) * step + 0.0; };
    // On a level or upright face the place is rounded to whole millimetres, because nobody means 17.3829. It stays on the face.
    QString text[3];
    for (int i = 0; i < 3; ++i) text[i] = QString::fromStdString(format(std::round((across >= 0 && i != across ? rounded(p[i], 1) : p[i]) * 1e6) / 1e6 + 0.0));
    Field &f = fields_[static_cast<std::size_t>(place_)];
    if (another && f.param.type == ParamType::Points && !static_cast<QLineEdit *>(f.inputs.back())->text().isEmpty()) add_place(static_cast<std::size_t>(place_), nullptr);
    for (std::size_t i = 0; i < 3; ++i) static_cast<QLineEdit *>(f.inputs[f.inputs.size() - 3 + i])->setText(text[i]);
    if (definition_->name == "hole" && across >= 0) // drills into the face
        for (const Field &d : fields_)
            if (d.param.type == ParamType::Direction)
                if (auto *box = qobject_cast<QComboBox *>(d.inputs[0])) box->setCurrentIndex(std::max(0, box->findData(QString(n[across] > 0 ? "-" : "") + QChar("xyz"[across]))));
    changed();
}

void Panel::set_value(const std::string &name, const QString &text) {
    for (const Field &f : fields_)
        if (auto *edit = f.param.name == name && f.inputs.size() == 1 ? qobject_cast<QLineEdit *>(f.inputs[0]) : nullptr) edit->setText(text);
    changed();
}

void Panel::show_problem(const QString &text) {
    problem_->setText(text);
    problem_->setVisible(!text.isEmpty());
    // The geometry says "About 5.9 mm still works." A test checks that this keeps working.
    static const QRegularExpression size("About ([0-9.]+) mm still works");
    const auto found = size.match(text);
    repair_value_ = found.hasMatch() ? found.captured(1) : QString();
    repair_->setText("Use " + repair_value_ + " mm");
    repair_->setVisible(found.hasMatch());
}
QString Panel::problem() const { return problem_->isHidden() ? QString() : problem_->text(); }

void Panel::changed() {
    if (filling_ || !definition_) return;
    ok_->setEnabled(!command().is_null());
    if (on_change) on_change();
}

} // namespace cad::gui
