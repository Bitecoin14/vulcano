// SPDX-License-Identifier: LGPL-2.1-or-later
// Stand-in for FreeCAD's console. Messages are dropped; results are read from the solver's return values.
#pragma once
namespace Base {
struct ConsoleStandIn {
    template <class... Args> void log(const Args &...) const {}
    template <class... Args> void warning(const Args &...) const {}
};
inline const ConsoleStandIn &Console() {
    static const ConsoleStandIn console;
    return console;
}
} // namespace Base
