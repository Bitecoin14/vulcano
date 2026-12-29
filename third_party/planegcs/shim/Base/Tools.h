// SPDX-License-Identifier: LGPL-2.1-or-later
// Stand-in for the only part of FreeCAD's Tools.h that the solver uses.
#pragma once
#include <chrono>
namespace Base {
class TimeElapsed {
public:
    static float diffTimeF(const TimeElapsed &from, const TimeElapsed &to) {
        return std::chrono::duration<float>(to.at_ - from.at_).count();
    }
private:
    std::chrono::steady_clock::time_point at_ = std::chrono::steady_clock::now();
};
} // namespace Base
