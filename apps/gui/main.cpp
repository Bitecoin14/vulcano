// SPDX-License-Identifier: LGPL-2.1-or-later
// Vulcano with a window. Usage: vulcano-gui [file]
#include "window.hpp"

#include <QApplication>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstring>

int measure(cad::gui::Window &window, const QString &out, const QString &part); // measure.cpp

int main(int argc, char **argv) {
#ifdef __linux__
    // OCCT draws through GLX, so on Wayland the window goes through XWayland.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
    qputenv("QT_XCB_GL_INTEGRATION", "xcb_glx");
#endif
    QSurfaceFormat::setDefaultFormat(cad::gui::Viewport::format());
    QApplication app(argc, argv);
    QApplication::setApplicationName("Vulcano");
    QApplication::setApplicationVersion(VULCANO_VERSION);
    QApplication::setStyle("Fusion");

    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(folder);
    if (argc == 2 && std::strcmp(argv[1], "--measure") == 0) return 2; // without a file for the result, a window would open and wait
    const bool measuring = argc > 2 && std::strcmp(argv[1], "--measure") == 0; // must not change the user's settings
    QTemporaryDir other;
    cad::gui::Window window(measuring ? other.path() : folder);
    window.resize(1280, 800);
    window.show();
    const QStringList arguments = app.arguments();
    if (arguments.size() > 2 && arguments[1] == "--measure") return measure(window, arguments[2], arguments.value(3)); // for scripts/bench.py
    if (arguments.size() > 1) window.open(cad::from_utf8(QFileInfo(arguments[1]).absoluteFilePath().toStdString()));
    return app.exec();
}
