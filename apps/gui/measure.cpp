// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Measures the limits from docs/plan/PERFORMANCE.md in the real window: vulcano-gui --measure result.json [part.vpart]
#include "files.hpp"
#include "process.hpp"
#include "window.hpp"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMouseEvent>
#include <QThread>
#include <QTimer>

#include <algorithm>

using cad::Json;

int measure(cad::gui::Window &window, const QString &out, const QString &part) {
    Json result;
    const auto settle = [&] {
        do QApplication::processEvents(QEventLoop::AllEvents, 5);
        while (window.busy());
        QApplication::processEvents();
    };
    const auto megabytes = [] { return std::round(static_cast<double>(cad::used_memory()) / 1048576 * 10) / 10; };
    const auto times = [](std::vector<double> ms) {
        std::sort(ms.begin(), ms.end());
        return Json{{"median_ms", ms[ms.size() / 2]}, {"p95_ms", ms[ms.size() * 95 / 100]}, {"worst_ms", ms.back()}};
    };
    settle();
    result["start_ms"] = std::round(cad::process_age() * 1000);
    result["start_page_mb"] = megabytes();

    window.start_new();
    settle();
    result["empty_part_mb"] = megabytes();
    cad::gui::Viewport &view = window.viewport();
    result["graphics"] = view.graphics().toStdString();

    QElapsedTimer time;
    time.start();
    if (part.isEmpty()) window.open_example("bracket");
    else window.open(cad::from_utf8(part.toStdString()));
    settle();
    result["open_ms"] = time.elapsed();
    result["part_mb"] = megabytes();
    std::size_t triangles = 0;
    for (const auto &body : window.model().bodies) triangles += body->triangles();
    result["triangles"] = triangles;

    view.wait_for_graphics(true);
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButton button) {
        QMouseEvent e(type, at, view.mapToGlobal(at), button, button, {});
        QApplication::sendEvent(&view, &e);
    };
    std::vector<double> hover, turn;
    for (int i = 0; i < 200; ++i) { // from the event to the finished picture, if there is a new one. Without the wait for the screen
        const QPointF at(view.width() * (0.2 + 0.6 * (i % 20) / 20.0), view.height() * (0.2 + 0.6 * (i / 20) / 10.0));
        time.restart();
        mouse(QEvent::MouseMove, at, Qt::NoButton);
        const double found = static_cast<double>(time.nsecsElapsed()) / 1e6;
        hover.push_back(found + (view.expects_picture() ? view.time_picture() : 0));
    }
    result["highlight"] = times(hover);
    QPointF at(view.width() / 2.0, view.height() / 2.0);
    mouse(QEvent::MouseButtonPress, at, Qt::RightButton);
    for (int i = 0; i < 100; ++i) {
        at += QPointF(4, 1);
        mouse(QEvent::MouseMove, at, Qt::RightButton);
        turn.push_back(view.time_picture());
    }
    mouse(QEvent::MouseButtonRelease, at, Qt::RightButton);
    result["turning"] = times(turn);

    std::vector<double> previews; // from the last key to the new picture
    if (!window.model().document.bodies().empty()) {
        window.start_tool("cylinder");
        settle();
        for (int i = 0; i < 10; ++i) {
            time.restart();
            window.panel().set_value("diameter", QString::number(21 + i));
            settle();
            previews.push_back(static_cast<double>(time.nsecsElapsed()) / 1e6);
        }
        window.cancel();
        settle();
        result["preview"] = times(previews);
    }
    for (const bool on : {true, false}) { // the first time makes the panel
        time.restart();
        window.show_heat(true);
        settle();
        result[on ? "heatmaps_first_ms" : "heatmaps_ms"] = static_cast<double>(time.nsecsElapsed()) / 1e6;
        window.show_heat(false);
        settle();
    }
    result["after_work_mb"] = megabytes();
    // Opens and closes a panel with its preview again and again. Memory must not keep growing. This needs a real event loop, as users have
    // it: only there does Qt delete the forms that were closed.
    Json growth = Json::array();
    QEventLoop loop;
    QTimer timer;
    int step = 0;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        if (window.busy()) return;
        if (step % 2 == 0) window.start_tool("box");
        else window.cancel();
        if (++step % 100 == 0) growth.push_back(megabytes());
        if (step == 400) timer.stop(), loop.quit();
    });
    timer.start(0);
    loop.exec();
    result["after_every_50_panels_mb"] = growth;

    for (time.restart(); time.elapsed() < 100;) QApplication::processEvents();
    const int before = view.pictures(); // must stay the same while nothing happens
    for (time.restart(); time.elapsed() < 1000; QThread::msleep(5)) QApplication::processEvents();
    result["pictures_while_idle"] = view.pictures() - before;
    cad::write_safely(cad::from_utf8(out.toStdString()), result.dump(2) + "\n", false);
    return 0;
}
