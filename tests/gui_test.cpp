// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Drives the window like a user: with the mouse in the 3D view, and by typing into the panel. Results are compared with formulas, and
// what is under the mouse with the pictures that the processor draws, which share no code with the graphics card.
// With VULCANO_PICTURES=folder, pictures of the window are kept there.
#include "error.hpp"
#include "files.hpp"
#include "journal.hpp"
#include "reactions.hpp"
#include "render.hpp"
#include "scene.hpp"
#include "window.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QToolButton>
#include <QTreeWidget>

#include <cmath>
#include <iostream>

using namespace cad;
using namespace cad::gui;
using Catch::Approx;

namespace {

const double kPi = std::acos(-1.0);

struct Desk { // a window as after the first start, with its own settings
    QTemporaryDir folder;
    Window window{folder.path()};

    explicit Desk(QSize size = {1366, 768}) {
        window.setAttribute(Qt::WA_DontShowOnScreen); // a real window, but nobody sees it
        window.resize(size);
        window.show();
        settle();
    }
    // Waits until everything is calculated and drawn.
    void settle() {
        QElapsedTimer time;
        time.start();
        do {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (time.elapsed() > 60000) FAIL("The window did not finish its work.");
            if (window.busy()) QThread::msleep(1);
        } while (window.busy());
        QApplication::processEvents();
        picture();
        INFO(window.viewport().problem().toStdString());
        REQUIRE(window.viewport().problem().isEmpty());
    }
    QImage picture() { return window.viewport().grabFramebuffer(); }
    void keep(const QString &name) {
        if (const QString out = qEnvironmentVariable("VULCANO_PICTURES"); !out.isEmpty()) CHECK(window.grab().save(out + "/" + name + ".png"));
    }
    void mouse(QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::KeyboardModifiers keys = {}) {
        Viewport &v = window.viewport();
        QMouseEvent e(type, at, v.mapToGlobal(at), button, type == QEvent::MouseButtonRelease ? Qt::NoButton : type == QEvent::MouseMove ? Qt::NoButton : button, keys);
        QApplication::sendEvent(&v, &e);
    }
    void click(const Vec3 &point, Qt::KeyboardModifiers keys = {}) {
        const QPointF at = window.viewport().on_screen(point);
        mouse(QEvent::MouseMove, at, Qt::NoButton, keys);
        mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, keys);
        mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, keys);
        settle();
    }
    void key(QWidget &to, int k) {
        QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier, k == Qt::Key_Return ? "\r" : QString());
        QApplication::sendEvent(&to, &e);
        settle();
    }
    // Types into the field of the panel with this name.
    void type(const QString &field, const QString &text) {
        for (QLineEdit *e : window.panel().findChildren<QLineEdit *>()) {
            if (e->accessibleName() != field) continue;
            e->clear();
            for (const QChar c : text) {
                QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
                QApplication::sendEvent(e, &press);
            }
            settle();
            return;
        }
        FAIL("There is no field called " << field.toStdString());
    }
    template <class Button> Button *button(QWidget &in, const QString &text) {
        for (Button *b : in.findChildren<Button *>())
            if (b->text() == text && !b->isHidden()) return b;
        FAIL("There is no button called " << text.toStdString());
        return nullptr;
    }
    void press(QWidget &in, const QString &text) {
        auto *b = button<QPushButton>(in, text);
        REQUIRE(b->isEnabled());
        b->click();
        settle();
    }
    void tool(const std::string &name) {
        window.start_tool(name);
        settle();
    }
    double volume() const { return geometry::measure(window.model().document.body()).volume; }
    std::vector<std::string> selected() {
        std::vector<std::string> out;
        for (const auto &p : window.viewport().selection()) out.push_back(p.text());
        return out;
    }
    void box() { // 40 x 30 x 10, with a corner at the origin
        window.start_new();
        settle();
        tool("box");
        press(window.panel(), "OK");
        REQUIRE(volume() == Approx(40 * 30 * 10));
    }
};

} // namespace

TEST_CASE("What is under the mouse agrees with the pictures from the processor", "[gui][view]") {
    Desk desk;
    Viewport &v = desk.window.viewport();
    for (const char *example : {"bracket", "flange"}) {
        desk.window.open_example(example);
        desk.settle();
        REQUIRE_FALSE(desk.window.on_start_page());
        desk.keep(example);
        const auto objects = scene(desk.window.model().document, 300, {}, 0.05);
        for (const std::string &from : render::view_names()) {
            v.look_from(from);
            desk.settle();
            render::Options options;
            options.view = from, options.width = 300, options.height = 240;
            const render::Drawn drawn = render::draw(objects, options);
            desk.mouse(QEvent::MouseMove, {2, 2}, Qt::NoButton); // nothing is lit up
            const QImage picture = desk.picture();
            const QColor empty = picture.pixelColor(2, picture.height() - 3);
            int faces = 0, edges = 0, wrong = 0, invisible = 0;
            std::string first;
            for (int y = 6; y < options.height; y += 13)
                for (int x = 6; x < options.width; x += 13) {
                    const double dx = (x + 0.5 - options.width / 2.0) / drawn.pixels_per_mm, dy = (options.height / 2.0 - y - 0.5) / drawn.pixels_per_mm;
                    const Vec3 point{drawn.centre.x + drawn.right.x * dx + drawn.up.x * dy, drawn.centre.y + drawn.right.y * dx + drawn.up.y * dy, drawn.centre.z + drawn.right.z * dx + drawn.up.z * dy};
                    if (const QPointF at = v.on_screen(point); !v.rect().adjusted(3, 3, -3, -3).contains(at.toPoint()) || (at.x() > v.width() - 150 && at.y() < 150)) continue; // outside, or behind the cube
                    desk.mouse(QEvent::MouseMove, v.on_screen(point), Qt::NoButton);
                    const auto under = v.under_mouse();
                    const std::int32_t seen = drawn.seen[static_cast<std::size_t>(y) * static_cast<std::size_t>(options.width) + static_cast<std::size_t>(x)];
                    const std::string wanted = seen < 0 ? "" : drawn.faces[static_cast<std::size_t>(seen)].face;
                    if (!under.empty() && under[0].kind == render::Picked::Kind::Edge) { // close to an edge, which goes first
                        ++edges;
                        continue;
                    }
                    // Points right next to the border of a face may count as either side, because the two pictures have different pixels.
                    bool border = false;
                    for (int ny = y - 1; ny <= y + 1; ++ny)
                        for (int nx = x - 1; nx <= x + 1; ++nx) border = border || drawn.seen[static_cast<std::size_t>(ny) * static_cast<std::size_t>(options.width) + static_cast<std::size_t>(nx)] != seen;
                    if (border) continue;
                    const QPoint pixel = (v.on_screen(point) * v.devicePixelRatioF()).toPoint();
                    if ((picture.pixelColor(pixel) == empty) != wanted.empty()) ++invisible; // drawn where nothing is, or the other way round
                    const std::string got = under.empty() ? "" : under[0].text();
                    if (!got.empty()) ++faces;
                    if (got != wanted) {
                        if (++wrong == 1) first = "at " + std::to_string(x) + ", " + std::to_string(y) + ": \"" + got + "\" instead of \"" + wanted + "\"";
                    }
                }
            INFO(example << " from " << from << ": " << faces << " faces, " << edges << " edges, " << wrong << " wrong, first " << first);
            CHECK(faces > 20);
            CHECK(wrong == 0);
            CHECK(invisible == 0);
        }
    }
}

TEST_CASE("Only draws when something changes", "[gui][view]") {
    Desk desk;
    desk.box();
    Viewport &v = desk.window.viewport();
    for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10), QThread::msleep(5); // late messages from the system
    const int before = v.pictures();
    for (int i = 0; i < 20; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10), QThread::msleep(5);
    CHECK(v.pictures() == before);
    // The background in a corner has exactly the colour of the theme, so nothing converts colours on the way.
    const QImage picture = desk.picture();
    const auto same = [](const QColor &a, const QColor &b) { return std::abs(a.red() - b.red()) <= 1 && std::abs(a.green() - b.green()) <= 1 && std::abs(a.blue() - b.blue()) <= 1; };
    CHECK(same(picture.pixelColor(5, picture.height() - 5), desk.window.colours().view));
    desk.window.set_dark(!desk.window.colours().dark);
    desk.settle();
    CHECK(same(desk.picture().pixelColor(5, picture.height() - 5), desk.window.colours().view));
    desk.keep("other_theme");
}

TEST_CASE("Rounding an edge with the mouse", "[gui][tools]") {
    Desk desk;
    desk.box();
    desk.click({20, 0, 10}); // the front edge at the top
    REQUIRE(desk.selected() == std::vector<std::string>{"box1/front & box1/top"});
    { // the edge lights up, in a line that nobody can overlook
        const QColor accent = desk.window.colours().accent;
        const QPoint at = desk.window.viewport().on_screen({5, 0, 10}).toPoint();
        const QImage picture = desk.picture();
        int lit = 0;
        for (int dy = -8; dy <= 8; ++dy) {
            const QColor c = picture.pixelColor(at.x(), at.y() + dy);
            lit += std::abs(c.red() - accent.red()) + std::abs(c.green() - accent.green()) + std::abs(c.blue() - accent.blue()) < 90;
        }
        CHECK(lit >= 3);
        CHECK(lit <= 8);
    }
    desk.keep("selected");
    desk.button<QToolButton>(desk.window.viewport(), "Fillet")->click(); // next to the selection
    desk.settle();
    REQUIRE(desk.window.panel().is_open());
    desk.type("Radius", "3");
    desk.keep("preview");
    CHECK(desk.volume() == Approx(12000)); // only a preview

    // A second edge, while the preview is shown.
    desk.click({40, 15, 10});
    CHECK(desk.selected().size() == 2);
    desk.click({40, 15, 10}); // and not after all
    CHECK(desk.selected().size() == 1);
    desk.key(desk.window.viewport(), Qt::Key_Return);
    CHECK_FALSE(desk.window.panel().is_open());
    CHECK(desk.volume() == Approx(12000 - (1 - kPi / 4) * 9 * 40).epsilon(1e-6));
    CHECK(desk.window.model().document.features.size() == 2);

    // One step back and forward.
    desk.button<QToolButton>(desk.window, "")->parentWidget();
    desk.window.run({{"cmd", "undo"}});
    desk.settle();
    CHECK(desk.volume() == Approx(12000));
    desk.window.run({{"cmd", "redo"}});
    desk.settle();
    CHECK(desk.window.model().document.features.size() == 2);
}

TEST_CASE("A preview leaves no trace when it is cancelled", "[gui][tools]") {
    Desk desk;
    desk.box();
    desk.mouse(QEvent::MouseMove, {3, 3}, Qt::NoButton);
    desk.settle();
    const QImage before = desk.picture();
    desk.tool("cylinder");
    const QImage during = desk.picture();
    CHECK(during != before);
    desk.press(desk.window.panel(), "Cancel");
    CHECK(desk.window.model().document.features.size() == 1);
    desk.window.viewport().fit(); // the view was a little narrower next to the panel
    desk.settle();
    const QImage after = desk.picture();
    REQUIRE(after.size() == before.size());
    CHECK(after == before);
}

TEST_CASE("A radius that is too large comes with a button that repairs it", "[gui][tools]") {
    Desk desk;
    desk.box();
    desk.click({20, 0, 10});
    desk.tool("fillet");
    desk.type("Radius", "50");
    CHECK(desk.window.panel().problem().contains("too large"));
    desk.keep("too_large");
    QPushButton *repair = nullptr;
    for (QPushButton *b : desk.window.panel().findChildren<QPushButton *>())
        if (b->text().startsWith("Use ") && !b->isHidden()) repair = b;
    REQUIRE(repair);
    repair->click();
    desk.settle();
    CHECK(desk.window.panel().problem().isEmpty());
    desk.press(desk.window.panel(), "OK");
    const double r = desk.window.model().document.features.back().args["radius"].get<double>();
    CHECK(r > 5);
    CHECK(r <= 10); // the box is 10 mm high
    CHECK(desk.volume() == Approx(12000 - (1 - kPi / 4) * r * r * 40).epsilon(1e-6));
}

TEST_CASE("Drilling where the mouse clicks, from any side", "[gui][tools]") {
    Desk desk;
    desk.box();
    desk.tool("hole");
    desk.type("Diameter", "4");
    CHECK_FALSE(desk.button<QPushButton>(desk.window.panel(), "OK")->isEnabled()); // nobody knows where yet
    desk.click({10, 15, 10});
    desk.click({30, 15, 10}, Qt::ShiftModifier); // one more
    desk.keep("holes");
    desk.press(desk.window.panel(), "OK");
    const Json &args = desk.window.model().document.features.back().args;
    INFO(args.dump());
    REQUIRE(args["at"].size() == 2);
    CHECK(args["at"][0][2] == 10); // exactly on the face
    CHECK(std::abs(args["at"][0][0].get<double>() - 10) <= 1);
    CHECK(desk.volume() == Approx(12000 - 2 * kPi * 4 * 10).epsilon(1e-6));

    desk.tool("hole");
    desk.type("Diameter", "4");
    desk.click({20, 0, 5}); // the front: drilled towards the back, 30 mm deep
    desk.press(desk.window.panel(), "OK");
    CHECK(desk.window.model().document.features.back().args["direction"] == "y");
    CHECK(desk.volume() == Approx(12000 - 2 * kPi * 4 * 10 - kPi * 4 * 30).epsilon(1e-6));
}

TEST_CASE("Changing features, parameters and rules", "[gui][panel]") {
    Desk desk;
    desk.box();
    desk.tool("set_parameter");
    desk.type("Name", "length");
    desk.type("Value", "50 mm");
    desk.press(desk.window.panel(), "OK");
    desk.window.edit("box1");
    desk.settle();
    desk.type("Size x", "length");
    desk.press(desk.window.panel(), "OK");
    CHECK(desk.volume() == Approx(50 * 30 * 10));
    desk.window.edit("length");
    desk.settle();
    desk.type("Value", "length2"); // unknown
    CHECK(desk.window.panel().problem().contains("length2"));
    desk.type("Value", "60 mm");
    desk.press(desk.window.panel(), "OK");
    CHECK(desk.volume() == Approx(60 * 30 * 10));

    desk.tool("set_check");
    desk.type("Name", "short");
    desk.button<QToolButton>(desk.window.panel(), "More options")->click();
    desk.type("At most", "55 mm");
    desk.press(desk.window.panel(), "OK");
    REQUIRE(desk.window.model().checks.size() == 1);
    CHECK_FALSE(desk.window.model().checks[0].good);
    desk.keep("tree");
}

TEST_CASE("Every command has a panel, and its example goes through it unchanged", "[gui][panel]") {
    Desk desk;
    desk.window.start_new();
    desk.settle();
    desk.window.run(Json::parse(R"([{"cmd": "box", "name": "plate", "size": [100, 60, 20]}, {"cmd": "box", "name": "lid", "size": [20, 20, 5], "corner": [0, 0, 20], "operation": "new"},
        {"cmd": "sketch", "name": "outline", "shapes": [{"shape": "rectangle", "size": [10, 10], "corner": [120, 0]}]}])"));
    desk.settle();
    REQUIRE(desk.window.model().document.features.size() == 3);
    const Document document = desk.window.model().document;
    for (const Definition &d : definitions()) {
        const bool own = std::any_of(d.params.begin(), d.params.end(), [](const Param &p) { return p.type == ParamType::Shapes || p.type == ParamType::Object; });
        if (own || d.params.empty()) continue; // sketches get their own tools, and "edit" is what the panel itself sends
        Json wanted = example(d.name);
        INFO(d.name << ": " << wanted.dump());
        Json values = wanted;
        values.erase("cmd");
        desk.window.panel().open(d, values, document);
        const Json got = desk.window.panel().command();
        INFO("panel: " << got.dump());
        // The order may differ, and "40 mm" stays a text.
        CHECK(nlohmann::json(got) == nlohmann::json(wanted));
    }
    desk.window.cancel();
}

TEST_CASE("Saving, opening and exporting", "[gui][files]") {
    Desk desk;
    desk.window.open_example("bracket");
    desk.settle();
    const double volume = desk.volume();
    const std::filesystem::path folder = from_utf8(desk.folder.path().toStdString()), file = folder / from_utf8("Prüfstück é.vpart");
    CHECK_FALSE(desk.window.model().unsaved);
    desk.window.run({{"cmd", "set_parameter"}, {"name", "width"}, {"value", "110 mm"}});
    desk.settle();
    CHECK(desk.window.model().unsaved);
    CHECK(desk.window.windowTitle().startsWith("* "));
    desk.window.save(file);
    desk.settle();
    CHECK_FALSE(desk.window.model().unsaved);
    const double larger = desk.volume();
    CHECK(larger > volume);
    for (const char *name : {"out.step", "out.stl"}) {
        desk.window.export_to(folder / name);
        desk.settle();
        CHECK(std::filesystem::file_size(folder / name) > 1000);
        desk.window.start_new();
        desk.settle();
        CHECK(desk.window.model().document.features.empty());
        desk.window.open(folder / name);
        desk.settle();
        CHECK(desk.window.model().bodies.size() == 1);
        CHECK(desk.window.model().file.empty()); // "Save" must not write over the STEP file
        desk.window.open(file);
        desk.settle();
        CHECK(desk.volume() == Approx(larger));
    }
    // A damaged file changes nothing.
    write_safely(folder / "bad.vpart", "this is not a part", false);
    desk.window.open(folder / "bad.vpart");
    desk.settle();
    CHECK(desk.window.hint().startsWith("Problem: "));
    CHECK(desk.volume() == Approx(larger));

    Window second(desk.folder.path()); // shows the file on its start page
    int found = 0;
    for (QPushButton *b : second.findChildren<QPushButton *>()) found += b->accessibleName() == QString::fromUtf8("Prüfstück é");
    CHECK(found == 1);
}

TEST_CASE("Steps that were not saved come back after a crash", "[gui][files]") {
    Desk desk;
    desk.box();
    desk.tool("hole");
    desk.click({10, 15, 10});
    desk.press(desk.window.panel(), "OK");
    const double volume = desk.volume();

    // What a crash leaves behind: the file with the steps, but no program that uses it.
    const std::filesystem::path folder = from_utf8(desk.folder.path().toStdString());
    std::filesystem::path journal;
    for (const auto &entry : std::filesystem::directory_iterator(folder))
        if (entry.path().extension() == ".jsonl") journal = entry.path();
    REQUIRE_FALSE(journal.empty());

    Desk after;
    const std::filesystem::path other = from_utf8(after.folder.path().toStdString());
    std::filesystem::copy_file(journal, other / "recovery-1-1.jsonl");
    Window second(after.folder.path()); // the program is started again
    second.setAttribute(Qt::WA_DontShowOnScreen);
    second.resize(1366, 768);
    second.show();
    const auto settle = [&] { do QApplication::processEvents(); while (second.busy()); QApplication::processEvents(); };
    settle();
    QPushButton *back = nullptr;
    for (QPushButton *b : second.findChildren<QPushButton *>())
        if (b->text() == "Get it back" && b->isVisible()) back = b;
    REQUIRE(back);
    if (const QString out = qEnvironmentVariable("VULCANO_PICTURES"); !out.isEmpty()) second.grab().save(out + "/lost.png");
    back->click();
    settle();
    CHECK(second.model().document.features.size() == 2);
    CHECK(geometry::measure(second.model().document.body()).volume == Approx(volume));
    CHECK(second.model().unsaved);
    CHECK_FALSE(std::filesystem::exists(other / "recovery-1-1.jsonl"));

    // A second crash, before the part that came back was saved. The new file has no steps, but must not be thrown away.
    const QTemporaryDir again;
    const std::filesystem::path last = from_utf8(again.path().toStdString()) / "recovery-1-2.jsonl";
    for (const auto &entry : std::filesystem::directory_iterator(other))
        if (entry.path().extension() == ".jsonl" && Journal::read(entry.path()).unsaved) std::filesystem::copy_file(entry.path(), last);
    REQUIRE(std::filesystem::exists(last));
    {
        Window fourth(again.path());
        for (int i = 0; i < 20 || fourth.busy(); ++i) QApplication::processEvents(), QThread::msleep(1);
        bool offered = false;
        for (QPushButton *b : fourth.findChildren<QPushButton *>()) offered |= b->text() == "Get it back" && b->isVisibleTo(&fourth);
        CHECK(offered);
        CHECK(std::filesystem::exists(last));
    }

    // A window that is still open is left alone, and one that was closed normally leaves nothing.
    {
        Window third(desk.folder.path());
        for (int i = 0; i < 20 || third.busy(); ++i) QApplication::processEvents(), QThread::msleep(1);
        for (QPushButton *b : third.findChildren<QPushButton *>())
            if (b->text() == "Get it back") CHECK_FALSE(b->isVisibleTo(&third));
    }
    int journals = 0;
    for (const auto &entry : std::filesystem::directory_iterator(folder)) journals += entry.path().extension() == ".jsonl";
    CHECK(journals == 1);
}

TEST_CASE("Work goes on when nothing can be written for recovery", "[gui][files]") {
    const QTemporaryDir folder;
    const QString blocked = folder.filePath("a file, not a folder");
    write_safely(from_utf8(blocked.toStdString()), "x", false);
    Window window(blocked);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(1366, 768);
    window.show();
    const auto settle = [&] { do QApplication::processEvents(); while (window.busy()); QApplication::processEvents(); };
    const auto says = [&](const QString &part) {
        const auto labels = window.findChildren<QLabel *>();
        return std::any_of(labels.begin(), labels.end(), [&](const QLabel *l) { return l->isVisible() && l->text().contains(part); });
    };
    window.start_new();
    settle();
    CHECK(says("Save often"));
    window.run(Json{{"cmd", "box"}, {"size", {40, 30, 10}}});
    settle();
    CHECK(window.model().document.features.size() == 1);
    window.save(from_utf8(folder.filePath("part.vpart").toStdString()));
    settle();
    CHECK_FALSE(window.model().unsaved);
}

// Goal of step U3 in docs/plan/UI.md: examples/bracket.json, but with the toolbar, the mouse and the keyboard.
TEST_CASE("The example bracket can be made without a script", "[gui][tools]") {
    Desk desk;
    desk.button<QPushButton>(desk.window, "New part")->click();
    desk.settle();
    const auto parameter = [&](const QString &name, const QString &value) {
        desk.tool("set_parameter");
        desk.type("Name", name);
        desk.type("Value", value);
        desk.press(desk.window.panel(), "OK");
    };
    parameter("width", "100 mm"), parameter("depth", "60 mm"), parameter("height", "60 mm"), parameter("thickness", "10 mm"), parameter("edge", "depth / 4"), parameter("bolt", "8 mm");
    const auto box = [&](const QString &x, const QString &z) {
        desk.tool("box");
        desk.type("Size x", x), desk.type("Size y", "depth"), desk.type("Size z", z);
        desk.press(desk.window.panel(), "OK");
        desk.window.viewport().fit();
        desk.settle();
    };
    box("width", "thickness"), box("thickness", "height");

    desk.tool("hole"); // the first two with the mouse, the others typed
    desk.type("Diameter", "bolt");
    desk.click({30, 15, 10});
    desk.click({30, 45, 10}, Qt::ShiftModifier);
    CHECK(desk.window.panel().command()["at"] == Json::parse("[[30, 15, 10], [30, 45, 10]]"));
    desk.press(desk.window.panel(), "OK");
    const auto hole = [&](const QString &x, const QString &y, const QString &z, const QString &direction) {
        desk.tool("hole");
        desk.type("Diameter", "bolt");
        desk.type("Place x", x), desk.type("Place y", y), desk.type("Place z", z);
        for (QComboBox *c : desk.window.panel().findChildren<QComboBox *>())
            if (c->accessibleName() == "Direction" && !direction.isEmpty()) {
                c->setCurrentIndex(c->findData(direction));
                emit c->activated(c->currentIndex());
            }
        desk.settle();
        desk.press(desk.window.panel(), "OK");
    };
    hole("width - 15 mm", "edge", "thickness", ""), hole("width - 15 mm", "depth - edge", "thickness", "");
    hole("0", "edge", "height - 20 mm", "x"), hole("0", "depth - edge", "height - 20 mm", "x");

    desk.click({10, 30, 10}); // the inner edge
    desk.tool("fillet");
    desk.type("Radius", "8");
    desk.key(desk.window.viewport(), Qt::Key_Return);
    desk.click({10, 30, 60}); // the upper one
    desk.tool("chamfer");
    desk.type("Distance", "2");
    desk.key(desk.window.viewport(), Qt::Key_Return);
    desk.keep("bracket_by_hand");
    const geometry::Measures by_hand = geometry::measure(desk.window.model().document.body());
    for (const Feature &f : desk.window.model().document.features) {
        INFO(f.name << ": " << f.problem);
        CHECK(f.problem.empty());
    }

    // The same with the sum of its parts: two boxes, less what they share, six holes, a rounded inner edge and a bevel.
    const double holes = 6 * kPi * 16 * 10, inner = (1 - kPi / 4) * 64 * 60, bevel = 2 * 2 / 2.0 * 60;
    CHECK(by_hand.volume == Approx(100 * 60 * 10 + 10 * 60 * 50 - holes + inner - bevel).epsilon(1e-6));
    desk.window.open_example("bracket");
    desk.settle();
    CHECK(desk.volume() == Approx(by_hand.volume).epsilon(1e-9));
    CHECK(geometry::measure(desk.window.model().document.body()).area == Approx(by_hand.area).epsilon(1e-9));
}

TEST_CASE("The heatmaps show what each feature costs", "[gui][heat]") {
    Desk desk;
    perf::Reactions::instance().clear();
    desk.box();
    CHECK(desk.window.heat() == nullptr); // costs nothing until somebody wants to see it
    desk.window.run({{"cmd", "hole"}, {"diameter", 8}, {"at", {20, 15, 10}}});
    desk.settle();
    desk.mouse(QEvent::MouseMove, {2, 2}, Qt::NoButton);
    const QImage before = desk.picture();

    desk.window.findChild<QToolButton *>("memory")->click();
    desk.settle();
    const QImage plain = desk.picture(); // the panel makes the view smaller
    HeatPanel *heat = desk.window.heat();
    REQUIRE(heat);
    desk.keep("heat-features");
    QTreeWidget &features = heat->features();
    REQUIRE(features.topLevelItemCount() == 2);
    const auto number = [](const QTreeWidgetItem *item, int column) { return item->data(column, Qt::UserRole).toDouble(); };
    std::map<std::string, std::size_t> triangles; // counted by the name of the face, by another way than the panel
    std::size_t all = 0;
    for (const auto &body : desk.window.model().bodies) {
        all += body->triangles();
        for (const auto &[face, n] : body->triangles_of_faces()) triangles[face.rfind("hole1", 0) == 0 ? "hole1" : "box1"] += n;
    }
    double sum = 0;
    for (int i = 0; i < 2; ++i) {
        const QTreeWidgetItem *item = features.topLevelItem(i);
        CHECK(number(item, 2) > 0); // both were calculated just now
        CHECK(number(item, 3) > 0);
        CHECK(number(item, 4) == static_cast<double>(triangles[item->text(1).toStdString()]));
        sum += number(item, 4);
    }
    CHECK(sum == static_cast<double>(all));
    CHECK(heat->note().startsWith("Together "));

    // The row under the mouse lights up its faces, and only as long as the mouse is there.
    QTreeWidgetItem *hole = features.findItems("hole1", Qt::MatchExactly, 1).value(0);
    REQUIRE(hole);
    emit features.itemEntered(hole, 1);
    CHECK_FALSE((desk.picture() == plain));
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(heat, &leave);
    CHECK((desk.picture() == plain));

    // Every face with a colour for its triangles. All faces of a box have the same number, so all get the darkest colour.
    heat->show_tab(HeatPanel::Tab::Model);
    desk.settle();
    desk.keep("heat-model");
    CHECK_FALSE((desk.picture() == plain));
    REQUIRE(heat->faces().topLevelItemCount() == static_cast<int>(triangles.size()) + 5); // 6 of the box, and the wall
    CHECK(number(heat->faces().topLevelItem(0), 1) >= number(heat->faces().topLevelItem(1), 1));

    // How quickly the window answered.
    heat->show_tab(HeatPanel::Tab::Reaction);
    desk.settle();
    desk.keep("heat-reaction");
    const auto row = [](HeatGrid &grid, std::string_view name) {
        for (const HeatGrid::Row &r : grid.rows())
            if (r.name == QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))) return static_cast<int>(r.cells.size());
        return 0;
    };
    CHECK(row(heat->reaction(), "OK in a tool") == static_cast<int>(perf::kReactionColumns)); // the box
    CHECK(row(heat->reaction(), "Delete and other changes") > 0);                             // the hole, by a command
    CHECK(row(heat->reaction(), "Open the heatmaps") > 0);
    CHECK(row(heat->reaction(), "Save") == 0);

    heat->show_tab(HeatPanel::Tab::Now);
    desk.settle();
    desk.keep("heat-now");
    CHECK(row(heat->now(), "Rendering") == 60);
    CHECK(row(heat->now(), "Commands") == 60);
    CHECK(row(heat->now(), "Saving") == 0);

    const std::filesystem::path page = desk.folder.filePath("times.html").toStdWString();
    desk.window.save_times(page);
    desk.settle();
    const std::string html = read_file(page);
    CHECK(html.find("hole1") != std::string::npos);

    // Double-clicking a feature opens it for changing.
    heat->show_tab(HeatPanel::Tab::Features);
    emit features.itemActivated(hole, 1);
    desk.settle();
    CHECK(desk.window.panel().is_open());
    desk.window.cancel();
    desk.window.show_heat(false);
    desk.settle();
    CHECK(desk.window.heat() == nullptr);
    CHECK((desk.picture() == before));
    for (const bool dark : {false, true}) {
        const Look l = look(dark);
        for (const QColor &c : l.heat) CHECK(contrast(c, on(c)) >= 4.5); // for the numbers in the cells
    }
}

TEST_CASE("The heatmaps keep up with the part", "[gui][heat]") {
    Desk desk;
    desk.window.open_example("bracket");
    desk.settle();
    desk.window.show_heat(true);
    desk.settle();
    HeatPanel *heat = desk.window.heat();
    REQUIRE(heat);
    const auto compare = [&] {
        const auto &features = desk.window.model().document.features;
        REQUIRE(heat->features().topLevelItemCount() == static_cast<int>(features.size()));
        std::size_t all = 0;
        for (const auto &body : desk.window.model().bodies) all += body->triangles();
        double sum = 0;
        for (int i = 0; i < heat->features().topLevelItemCount(); ++i) {
            CHECK(heat->features().topLevelItem(i)->text(1).toStdString() == features[static_cast<std::size_t>(i)].name);
            sum += heat->features().topLevelItem(i)->data(4, Qt::UserRole).toDouble();
        }
        CHECK(sum == static_cast<double>(all)); // every triangle belongs to exactly one feature
    };
    compare();
    desk.keep("heat-bracket");
    heat->show_tab(HeatPanel::Tab::Model);
    desk.settle();
    desk.keep("heat-bracket-model");
    desk.window.set_dark(true);
    desk.settle();
    desk.keep("heat-bracket-dark");
    const int rows = heat->features().topLevelItemCount();
    desk.window.run({{"cmd", "cylinder"}, {"name", "extra"}, {"diameter", 5}, {"height", 90}});
    desk.settle();
    CHECK(heat->features().topLevelItemCount() == rows + 1);
    compare();
    desk.window.run({{"cmd", "undo"}});
    desk.settle();
    CHECK(heat->features().topLevelItemCount() == rows);
    compare();
    desk.window.start_new();
    desk.settle();
    CHECK(heat->features().topLevelItemCount() == 0);
    CHECK(heat->note() == "The part is empty.");
}

TEST_CASE("An opened part has times only after measuring", "[gui][heat]") {
    Desk desk;
    desk.box();
    desk.window.run({{"cmd", "hole"}, {"diameter", 8}, {"at", {20, 15, 10}}});
    desk.settle();
    const std::filesystem::path file = desk.folder.filePath("part.vpart").toStdWString();
    desk.window.save(file);
    desk.settle();
    desk.window.open(file);
    desk.settle();
    desk.window.show_heat(true);
    desk.settle();
    HeatPanel *heat = desk.window.heat();
    REQUIRE(heat);
    for (int i = 0; i < 2; ++i) CHECK(heat->features().topLevelItem(i)->text(2) == "-");
    const bool undo = desk.window.model().can_undo;
    desk.button<QToolButton>(*heat, "Measure now")->click();
    desk.settle();
    for (int i = 0; i < 2; ++i) CHECK(heat->features().topLevelItem(i)->text(2) != "-");
    CHECK(desk.window.model().can_undo == undo); // the part didn't change
    CHECK(desk.volume() == Approx(40 * 30 * 10 - kPi * 16 * 10));
}

TEST_CASE("The parts of the window have room, and texts can be read", "[gui][view]") {
    Desk desk; // 1366 x 768
    desk.keep("start");
    desk.box();
    desk.tool("cylinder");
    desk.keep("panel");
    desk.window.show_heat(true); // its buttons are checked below
    desk.settle();
    desk.keep("panel-heat");
    desk.window.show_heat(false);
    desk.settle();
    // docs/plan/UI.md: at least 60% for the 3D view with both sides open.
    const QSize view = desk.window.viewport().size();
    CHECK(static_cast<double>(view.width()) * view.height() / (1366.0 * 768.0) >= 0.6);
    for (QToolButton *b : desk.window.findChildren<QToolButton *>())
        if (b->isVisible()) {
            INFO("a button in " << b->parentWidget()->objectName().toStdString() << ", " << b->parentWidget()->metaObject()->className() << ": " << b->text().toStdString() << b->toolTip().toStdString());
            CHECK(b->height() >= 28);
            CHECK(b->width() >= b->sizeHint().width()); // no cut off words
            CHECK_FALSE((b->accessibleName() + b->text()).isEmpty());
        }
    for (const bool dark : {false, true}) {
        const Look l = look(dark);
        INFO((dark ? "dark" : "light"));
        for (const QColor &back : {l.back, l.raised, l.hover}) {
            CHECK(contrast(l.ink, back) >= 7);
            CHECK(contrast(l.faint, back) >= 4.5);
            CHECK(contrast(l.error, back) >= 4.5);
        }
        CHECK(contrast(l.on_accent, l.accent) >= 4.5);
        CHECK(contrast(l.accent, l.view) >= 3);  // a selected edge on the background
        CHECK(contrast(l.edge, l.body) >= 3);
    }
    CHECK(contrast(Qt::black, Qt::white) == Approx(21));
}

int main(int argc, char **argv) {
#ifdef __linux__
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
    qputenv("QT_XCB_GL_INTEGRATION", "xcb_glx");
#endif
    QSurfaceFormat::setDefaultFormat(Viewport::format());
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    return Catch::Session().run(argc, argv);
}
