// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The pictures of recent files are read from the files themselves: every part contains a small one.
#include "start_page.hpp"

#include "files.hpp"
#include "look.hpp"
#include "zip.hpp"

#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace cad::gui {
namespace {

// The picture that every part file contains.
QPixmap picture_of(const QString &file) {
    QPixmap out;
    try {
        const auto entries = unzip(read_file(from_utf8(file.toStdString())));
        if (const auto it = entries.find("thumbnail.png"); it != entries.end()) out.loadFromData(reinterpret_cast<const uchar *>(it->second.data()), static_cast<uint>(it->second.size()), "PNG");
    } catch (const std::exception &) { // the file can still be opened, which says what is wrong with it
    }
    return out;
}

QPushButton *card(const QString &title, const QString &help, const QPixmap &picture, const QString &icon_name) {
    auto *button = new QPushButton;
    button->setObjectName("card");
    button->setAccessibleName(title);
    button->setToolTip(help);
    button->setFixedSize(168, 150);
    button->setCursor(Qt::PointingHandCursor);
    auto *layout = new QVBoxLayout(button);
    layout->setContentsMargins(8, 8, 8, 8);
    auto *image = new QLabel;
    image->setAlignment(Qt::AlignCenter);
    const double scale = button->devicePixelRatioF();
    if (picture.isNull()) image->setPixmap(icon(icon_name).pixmap(QSize(44, 44), scale));
    else {
        QPixmap small = picture.scaled(QSize(108, 100) * scale, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        small.setDevicePixelRatio(scale);
        image->setPixmap(small);
    }
    auto *text = new QLabel;
    text->setAlignment(Qt::AlignCenter);
    text->setText(text->fontMetrics().elidedText(title, Qt::ElideMiddle, 150));
    layout->addWidget(image, 1);
    layout->addWidget(text);
    for (QLabel *label : {image, text}) label->setAttribute(Qt::WA_TransparentForMouseEvents);
    return button;
}

QLabel *heading(const QString &text) {
    auto *label = new QLabel(text);
    label->setObjectName("heading");
    return label;
}

void clear(QGridLayout *grid) {
    while (QLayoutItem *item = grid->takeAt(0)) {
        if (item->widget()) item->widget()->setParent(nullptr), item->widget()->deleteLater();
        delete item;
    }
}

} // namespace

StartPage::StartPage() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *area = new QScrollArea;
    area->setWidgetResizable(true);
    outer->addWidget(area);
    auto *page = new QWidget;
    area->setWidget(page);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(48, 36, 48, 36);
    layout->setSpacing(12);

    lost_ = new QWidget;
    lost_->setObjectName("float");
    lost_->setAttribute(Qt::WA_StyledBackground);
    auto *lost = new QHBoxLayout(lost_);
    lost->setContentsMargins(14, 10, 14, 10);
    lost->addWidget(lost_text_ = new QLabel, 1);
    for (const bool yes : {true, false}) {
        auto *b = new QPushButton(yes ? "Get it back" : "Throw it away");
        if (yes) b->setObjectName("ok");
        connect(b, &QPushButton::clicked, this, [this, yes] { on_recover(yes); });
        lost->addWidget(b);
    }
    lost_->hide();
    layout->addWidget(lost_);

    auto *first = new QHBoxLayout;
    auto *make = new QPushButton("New part");
    make->setObjectName("ok");
    auto *open = new QPushButton("Open...");
    for (QPushButton *b : {make, open}) b->setMinimumSize(130, 38), first->addWidget(b);
    first->addStretch(1);
    layout->addLayout(first);
    connect(make, &QPushButton::clicked, this, [this] { on_new(); });
    connect(open, &QPushButton::clicked, this, [this] { on_open(); });

    layout->addSpacing(10);
    layout->addWidget(recent_title_ = heading("Recent"));
    recent_ = new QGridLayout;
    recent_->setSpacing(12);
    recent_->setAlignment(Qt::AlignLeft);
    layout->addLayout(recent_);
    layout->addSpacing(10);

    layout->addWidget(heading("Examples"));
    auto *examples = new QHBoxLayout;
    examples->setSpacing(12);
    for (const auto &[name, text, symbol] : {std::tuple{"bracket", "Angle bracket", "extrude"}, {"flange", "Flange, from a sketch", "revolve"}}) {
        QPushButton *b = card(text, "Opens a copy that you can change.", {}, symbol);
        connect(b, &QPushButton::clicked, this, [this, name = QString(name)] { on_example(name); });
        examples->addWidget(b);
    }
    examples->addStretch(1);
    layout->addLayout(examples);
    layout->addSpacing(10);

    question_ = new QWidget;
    auto *q = new QVBoxLayout(question_);
    q->setContentsMargins(0, 0, 0, 0);
    q->addWidget(heading("Which program do you know?"));
    auto *why = new QLabel("The mouse then turns and moves the view as you are used to. You can change this in the menu.");
    why->setObjectName("faint");
    q->addWidget(why);
    auto *answers = new QHBoxLayout;
    for (const MouseChoice &m : kMouseChoices) {
        auto *b = new QPushButton(m.text);
        b->setToolTip(m.help);
        connect(b, &QPushButton::clicked, this, [this, name = QString(m.name)] { on_mouse(name); });
        answers->addWidget(b);
    }
    answers->addStretch(1);
    q->addLayout(answers);
    layout->addWidget(question_);
    layout->addStretch(1);
}

void StartPage::show_lost(bool show, std::size_t steps) {
    lost_text_->setText(QString("Vulcano stopped before a part was saved. %1 can be brought back.").arg(steps == 0 ? QString("It") : steps == 1 ? QString("1 step") : QString("%1 steps").arg(steps)));
    lost_->setVisible(show);
}

void StartPage::show_question(bool show) { question_->setVisible(show); }

void StartPage::show_recent(const QStringList &files) {
    clear(recent_);
    int shown = 0;
    for (const QString &file : files) {
        const QFileInfo info(file);
        if (!info.exists() || shown == 5) continue;
        QPushButton *b = card(info.completeBaseName(), file, picture_of(file), "body");
        connect(b, &QPushButton::clicked, this, [this, file] { on_file(file); });
        recent_->addWidget(b, 0, shown++);
    }
    recent_title_->setVisible(shown > 0);
}

} // namespace cad::gui
